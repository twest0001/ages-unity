// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Gameplay
{
    /// <summary>What Burst jobs read to call ages_gplay.</summary>
    public static class GameplayShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesGplayApi>> Slot = SharedStatic<ApiSlot<AgesGplayApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The gplay system: its handle, the tag dictionary and the asset blobs registered
    /// with the library. Neither is in the state blob, so both are registered again
    /// into every new image, the dictionary first.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class GameplaySystem
    {
        public const string Name = "gplay";

        static SystemHandle<AgesGplayApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Assets = new Dictionary<ulong, byte[]>();
        static readonly HashSet<ulong> s_Live = new HashSet<ulong>(); // known to be in the loaded library
        static byte[] s_Dictionary;

        public static SystemHandle<AgesGplayApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesGplayApi>(Name, "com.twest.ages.gplay", AgesGplayH.AGES_GPLAY_API_MAJOR, GameplayShared.Slot);
                    s_Handle.Closed += s_Live.Clear;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

        public static SystemHandle<AgesGplayApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        public static void LoadDictionary(byte[] blob)
        {
            Handle.Complete();
            fixed (byte* p = blob)
                AgesCore.Check(Handle.Api.dict_load(Handle.Context, p, (ulong)blob.Length), "dict_load");
            s_Dictionary = blob;
        }

        public static void RegisterAsset(ulong id, byte[] blob)
        {
            // Cookers make a new array each time, so the same array is already there.
            if (s_Live.Contains(id) && s_Assets.TryGetValue(id, out var held) && ReferenceEquals(held, blob)) return;
            Handle.Complete();
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "asset_register");
            s_Assets[id] = blob;
            s_Live.Add(id);
        }

        public static void UnregisterAsset(ulong id)
        {
            if (s_Live.Contains(id))
            {
                Handle.Complete();
                AgesCore.Check(Handle.Api.asset_unregister(Handle.Context, id), "asset_unregister");
                s_Live.Remove(id);
            }
            s_Assets.Remove(id);
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesGplayApi api)
        {
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 });
        }

        /// <summary>The condition query as text, "IF a AND (b OR NOT c)".</summary>
        public static string Describe(ulong assetId)
        {
            uint length = 0;
            Handle.Api.cond_describe(Handle.Context, assetId, null, 0, &length);
            var buffer = new byte[length + 1];
            fixed (byte* p = buffer)
            {
                int r = Handle.Api.cond_describe(Handle.Context, assetId, p, (uint)buffer.Length, &length);
                return r >= 0 ? AgesCore.FromUtf8(p, (int)length) : AgesCore.ResultName(r);
            }
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesGplayApi table = *(AgesGplayApi*)api;
                if (s_Dictionary != null)
                    fixed (byte* p = s_Dictionary)
                    {
                        int d = table.dict_load(ctx, p, (ulong)s_Dictionary.Length);
                        if (d < 0)
                        {
                            Debug.LogWarning($"[ages] gplay dictionary did not load into the new image: {AgesCore.ResultName(d)}");
                            return false;
                        }
                    }
                foreach (var asset in s_Assets)
                {
                    int r = Register(asset.Key, asset.Value, ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] gplay asset {asset.Key} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
