// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The "terrain" system library, its asset registrations and hot-swap handling.
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Terrain
{
    public static class TerrainShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesTerrainApi>> Slot = SharedStatic<ApiSlot<AgesTerrainApi>>.GetOrCreate<Key>();
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class TerrainSystem
    {
        public const string Name = "terrain";
        public const string Package = "com.twest.ages.terrain";

        static SystemHandle<AgesTerrainApi> s_Handle;
        static string s_Error;
        static readonly Participant s_Participant = new Participant();
        static readonly Dictionary<ulong, (AgesTerrainAsset asset, int refs)> s_Assets =
            new Dictionary<ulong, (AgesTerrainAsset, int)>();

        /// <summary>Raised after a committed hot-swap: every GPU copy is stale.</summary>
        internal static event Action Swapped;
        /// <summary>Raised when the library is closed: every handle is gone.</summary>
        internal static event Action Closed;

        public static SystemHandle<AgesTerrainApi> Handle
        {
            get
            {
                if (s_Handle != null) return s_Handle;
                s_Handle = new SystemHandle<AgesTerrainApi>(Name, Package, AgesTerrainH.AGES_TERRAIN_API_MAJOR, TerrainShared.Slot);
                s_Handle.Closed += () =>
                {
                    s_Assets.Clear();
                    Closed?.Invoke();
                };
                HotSwap.Add(s_Participant);
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static string Error => s_Error;

        /// <summary>Opens the library on first use. False (logged once) when it cannot be used.</summary>
        public static bool TryOpen(out SystemHandle<AgesTerrainApi> handle)
        {
            handle = Handle;
            try
            {
                handle.Open();
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:terrain] cannot use the terrain library: {e.Message}");
                }
                return false;
            }
        }

        /// <summary>Registers an asset's data on first use. Pair with ReleaseAsset.</summary>
        internal static void AcquireAsset(AgesTerrainAsset asset)
        {
            ulong id = asset.Id;
            if (s_Assets.TryGetValue(id, out var e))
            {
                s_Assets[id] = (e.asset, e.refs + 1);
                return;
            }
            var h = Handle;
            h.Complete();
            AgesCore.Check(Register(h.Context, ref h.Api, asset), $"asset_register({asset.name})");
            s_Assets.Add(id, (asset, 1));
        }

        internal static void ReleaseAsset(ulong id)
        {
            if (!s_Assets.TryGetValue(id, out var e)) return;
            if (e.refs > 1)
            {
                s_Assets[id] = (e.asset, e.refs - 1);
                return;
            }
            s_Assets.Remove(id);
            var h = Handle;
            if (!h.IsAttached) return;
            h.Complete();
            h.Api.asset_unregister(h.Context, id);
        }

        static int Register(void* ctx, ref AgesTerrainApi api, AgesTerrainAsset asset)
        {
            var heights = asset.Heights;
            var weights = asset.Weights;
            var visibility = asset.Visibility;
            fixed (ushort* h = heights)
            fixed (byte* w = weights)
            fixed (byte* v = visibility)
            {
                var desc = new AgesTerrainAssetDesc
                {
                    size = (uint)sizeof(AgesTerrainAssetDesc),
                    version = AgesTerrainH.AGES_TERRAIN_ASSET_DESC_VERSION,
                    layout = asset.NativeLayout,
                    layer_count = (uint)asset.LayerCount,
                    heights = new AgesCview { data = h, count = (ulong)(heights?.Length ?? 0), stride = 2 },
                    weights = new AgesCview { data = w, count = (ulong)(weights?.Length ?? 0), stride = 1 },
                    visibility = new AgesCview { data = v, count = (ulong)(visibility?.Length ?? 0), stride = 1 },
                };
                return api.asset_register(ctx, asset.Id, &desc);
            }
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = *(AgesTerrainApi*)api;
                foreach (var pair in s_Assets)
                {
                    int r = Register(ctx, ref table, pair.Value.asset);
                    if (r >= 0) continue;
                    Debug.LogError($"[ages:terrain] swap: asset '{pair.Value.asset.name}' failed to register ({AgesCore.ResultName(r)})");
                    return false;
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => Swapped?.Invoke();
        }
    }
}
