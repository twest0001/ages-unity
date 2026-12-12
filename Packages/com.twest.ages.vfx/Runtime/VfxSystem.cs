// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Vfx
{
    public static class VfxShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesVfxApi>> Slot = SharedStatic<ApiSlot<AgesVfxApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "vfx" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class VfxSystem
    {
        public const string Name = "vfx";
        public const string Package = "com.twest.ages.vfx";

        static SystemHandle<AgesVfxApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesVfxApi> Handle
        {
            get
            {
                if (s_Handle == null)
                    s_Handle = new SystemHandle<AgesVfxApi>(Name, Package, AgesVfxH.AGES_VFX_API_MAJOR, VfxShared.Slot);
                return s_Handle;
            }
        }

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

        /// <summary>Opens the library on first use; logs a failure once.</summary>
        public static bool TryOpen()
        {
            try
            {
                Handle.Open();
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:vfx] cannot use the vfx library: {e.Message}");
                }
                return false;
            }
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif
    }

    /// <summary>A registered effect: its host id, cooked arrays and GPU copies.</summary>
    public sealed class VfxRegisteredEffect : IDisposable
    {
        public uint id;
        public VfxEffect asset;
        public CookedVfxEffect cooked;
        GraphicsBuffer _emitters, _curves;

        public GraphicsBuffer Emitters
        {
            get
            {
                if (_emitters == null)
                {
                    _emitters = new GraphicsBuffer(GraphicsBuffer.Target.Structured, cooked.emitters.Length, 448);
                    _emitters.SetData(cooked.emitters);
                }
                return _emitters;
            }
        }

        /// <summary>float4 per sample; never empty, so it can always be bound.</summary>
        public GraphicsBuffer Curves
        {
            get
            {
                if (_curves == null)
                {
                    int count = Math.Max(cooked.curves.Length, 1);
                    _curves = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count * 64, 16);
                    var data = new AgesVfxCurve[count];
                    cooked.curves.CopyTo(data, 0);
                    _curves.SetData(data);
                }
                return _curves;
            }
        }

        public void Dispose()
        {
            _emitters?.Dispose();
            _curves?.Dispose();
            _emitters = _curves = null;
        }
    }

    /// <summary>Host-owned effect assets: cooks, registers, and registers again for a swap
    /// or after an edit.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class VfxEffects
    {
        static readonly Dictionary<VfxEffect, VfxRegisteredEffect> s_ByAsset = new Dictionary<VfxEffect, VfxRegisteredEffect>();
        static readonly Dictionary<uint, VfxRegisteredEffect> s_ById = new Dictionary<uint, VfxRegisteredEffect>();
        static readonly HashSet<VfxEffect> s_Failed = new HashSet<VfxEffect>(); // until edited
        static uint s_NextId = 1;
        static bool s_Hooked;
        static readonly Participant s_Participant = new Participant();

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => VfxSystem.Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesVfxApi*)api;
                foreach (var e in s_ById.Values)
                    if (!Send(table, ctx, e)) return false;
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }

        public static VfxRegisteredEffect Find(uint id) => s_ById.TryGetValue(id, out var e) ? e : null;

        /// <summary>The registration of `asset`, creating it if needed; null if it cannot be cooked.</summary>
        public static VfxRegisteredEffect Register(VfxEffect asset)
        {
            Hook();
            if (s_ByAsset.TryGetValue(asset, out var found)) return found;
            if (s_Failed.Contains(asset)) return null;
            var cooked = VfxCooker.Cook(asset, out string error);
            if (cooked == null)
            {
                Debug.LogWarning($"[ages:vfx] {asset.name}: {error}", asset);
                s_Failed.Add(asset);
                return null;
            }
            var entry = new VfxRegisteredEffect { id = s_NextId++, asset = asset, cooked = cooked };
            var handle = VfxSystem.Handle;
            fixed (AgesVfxApi* api = &handle.Api)
                if (!Send(api, handle.Context, entry)) return null;
            s_ByAsset[asset] = entry;
            s_ById[entry.id] = entry;
            return entry;
        }

        static bool Send(AgesVfxApi* api, void* ctx, VfxRegisteredEffect e)
        {
            fixed (byte* p = e.cooked.blob)
            {
                var view = new AgesCview { data = p, count = (ulong)e.cooked.blob.Length, stride = 1 };
                int r = api->effect_register(ctx, e.id, &view);
                if (r >= 0) return true;
                Debug.LogError($"[ages:vfx] effect_register({e.asset.name}): {AgesCore.ResultName(r)}", e.asset);
                return false;
            }
        }

        static void OnChanged(VfxEffect asset)
        {
            s_Failed.Remove(asset);
            if (!s_ByAsset.TryGetValue(asset, out var entry)) return;
            var cooked = VfxCooker.Cook(asset, out _);
            if (cooked == null) return;
            var handle = VfxSystem.Handle;
            if (!handle.IsAttached) return;
            entry.Dispose();
            entry.cooked = cooked;
            fixed (AgesVfxApi* api = &handle.Api) Send(api, handle.Context, entry);
        }

        static void Hook()
        {
            if (s_Hooked) return;
            s_Hooked = true;
            HotSwap.Add(s_Participant);
            VfxEffect.Changed += OnChanged;
        }

        /// <summary>Forget every registration. Call after the world is destroyed.</summary>
        public static void Clear()
        {
            var handle = VfxSystem.Handle;
            foreach (var e in s_ById.Values)
            {
                if (handle.IsAttached) handle.Api.effect_unregister(handle.Context, e.id);
                e.Dispose();
            }
            s_ById.Clear();
            s_ByAsset.Clear();
            s_Failed.Clear();
        }
    }
}
