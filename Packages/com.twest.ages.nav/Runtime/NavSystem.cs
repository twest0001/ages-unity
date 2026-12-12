// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>What Burst jobs read to call ages_nav.</summary>
    public static class NavShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesNavApi>> Slot = SharedStatic<ApiSlot<AgesNavApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The nav system: its handle and the cooked tile assets registered with the library.
    /// Assets are not in the state blob, so they are registered again into a new image
    /// under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class NavSystem
    {
        public const string Name = "nav";
        public const string Package = "com.twest.ages.nav";

        sealed class Registration
        {
            public byte[] blob;
            public int users;
        }

        static SystemHandle<AgesNavApi> s_Handle;
        static readonly Dictionary<ulong, Registration> s_Assets = new Dictionary<ulong, Registration>();

        public static SystemHandle<AgesNavApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesNavApi>(Name, Package, AgesNavH.AGES_NAV_API_MAJOR, NavShared.Slot);
                    s_Handle.Closed += s_Assets.Clear;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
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

        public static SystemHandle<AgesNavApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        /// <summary>Registers a cooked tile blob, counted per user. The library copies it.</summary>
        internal static void AddAsset(ulong assetId, byte[] blob)
        {
            var handle = Open();
            handle.Complete();
            if (!s_Assets.TryGetValue(assetId, out var entry))
            {
                int r;
                fixed (byte* p = blob)
                    r = handle.Api.asset_register(handle.Context, assetId, p, (ulong)blob.Length);
                AgesHost.DrainLog();
                AgesCore.Check(r, "asset_register");
                s_Assets[assetId] = entry = new Registration { blob = blob };
            }
            entry.users++;
        }

        /// <summary>Counts an asset the library already holds (re-attach after a script reload).</summary>
        internal static void Keep(ulong assetId, byte[] blob)
        {
            if (!s_Assets.TryGetValue(assetId, out var entry)) s_Assets[assetId] = entry = new Registration { blob = blob };
            entry.users++;
        }

        internal static void ReleaseAsset(ulong assetId)
        {
            if (!s_Assets.TryGetValue(assetId, out var entry) || --entry.users > 0) return;
            s_Assets.Remove(assetId);
            if (!Handle.IsAttached) return;
            Handle.Complete();
            // ERR_STATE: a world this domain does not know about still uses it.
            Handle.Api.asset_unregister(Handle.Context, assetId);
            AgesHost.DrainLog();
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesNavApi*)api;
                if (table->size < sizeof(AgesNavApi)) return false;
                foreach (var pair in s_Assets)
                    fixed (byte* p = pair.Value.blob)
                        if (table->asset_register(ctx, pair.Key, p, (ulong)pair.Value.blob.Length) < 0)
                        {
                            Debug.LogError($"[ages nav] asset {pair.Key:X16} was refused by the new image");
                            return false;
                        }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
