// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Hsm
{
    /// <summary>What Burst jobs read to call ages_hsm.</summary>
    public static class HsmShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesHsmApi>> Slot = SharedStatic<ApiSlot<AgesHsmApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The hsm system: its handle and the asset blobs registered with the library.
    /// Assets are not in the state blob, so they are registered again into every
    /// new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class HsmSystem
    {
        public const string Name = "hsm";

        static SystemHandle<AgesHsmApi> s_Handle;
        // The blob of each asset known to be in the loaded library.
        static readonly Dictionary<ulong, byte[]> s_Live = new Dictionary<ulong, byte[]>();

        public static SystemHandle<AgesHsmApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesHsmApi>(Name, "com.twest.ages.hsm", AgesHsmH.AGES_HSM_API_MAJOR, HsmShared.Slot);
                    s_Handle.Closed += s_Live.Clear;
                    HotSwap.Add(new Assets());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesHsmApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        [Serializable]
        class Entry
        {
            [Tooltip("Identifier of the saved state machine asset.")]
            public ulong id;
            [Tooltip("Saved state machine data stored as base64 text.")]
            public string blob; // base64
            [Tooltip("Names of the states in the saved asset, in order.")]
            public string[] stateNames;
        }

        [Serializable]
        class Store { public List<Entry> assets = new List<Entry>(); }

        static Store s_Store;
        const string StoreKey = "Ages.Hsm.Assets";

        static Store Registry
        {
            get
            {
                if (s_Store != null) return s_Store;
#if UNITY_EDITOR
                string json = UnityEditor.SessionState.GetString(StoreKey, "");
                if (json.Length > 0) s_Store = JsonUtility.FromJson<Store>(json);
#endif
                return s_Store ?? (s_Store = new Store());
            }
        }

        static void SaveRegistry()
        {
#if UNITY_EDITOR
            UnityEditor.SessionState.SetString(StoreKey, JsonUtility.ToJson(Registry));
#endif
        }

        public static void RegisterAsset(ulong id, byte[] blob, string[] stateNames)
        {
            if (s_Live.TryGetValue(id, out var live) && ReferenceEquals(live, blob)) return; // Cook() makes a new array
            Handle.Complete();
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "asset_register");
            s_Live[id] = blob;
            var entry = new Entry { id = id, blob = Convert.ToBase64String(blob), stateNames = stateNames };
            int i = Registry.assets.FindIndex(a => a.id == id);
            if (i < 0) Registry.assets.Add(entry);
            else Registry.assets[i] = entry;
            SaveRegistry();
        }

        public static void ForgetAssets()
        {
            Registry.assets.Clear();
            s_Live.Clear();
            SaveRegistry();
        }

        public static string StateName(ulong assetId, uint state)
        {
            var names = Registry.assets.Find(a => a.id == assetId)?.stateNames;
            return names != null && state < names.Length ? names[state] : $"#{state}";
        }

        /// <summary>"root / errand / walk", plus the status and time in state.</summary>
        public static string Describe(AgesHsmInstance instance)
        {
            if (!TryGetInfo(instance, out var info)) return "(no such instance)";
            var parts = new List<string>();
            for (int i = 0; i < info.path_len && i < 8; i++) parts.Add(StateName(info.asset_id, info.path[i]));
            string status = info.status == AgesHsmH.AGES_HSM_STATUS_SUCCEEDED ? "succeeded"
                : info.status == AgesHsmH.AGES_HSM_STATUS_FAILED ? "failed" : "running";
            return $"{(parts.Count == 0 ? "(not entered)" : string.Join(" / ", parts))}  [{status}, {info.time_in_state:F1} s]";
        }

        public static bool TryGetInfo(AgesHsmInstance instance, out AgesHsmInstanceInfo info)
        {
            var i = new AgesHsmInstanceInfo { size = (uint)sizeof(AgesHsmInstanceInfo), version = AgesHsmH.AGES_HSM_INSTANCE_INFO_VERSION };
            bool ok = Handle.IsAttached && Handle.Api.instance_info(Handle.Context, instance, &i) >= 0;
            info = i;
            return ok;
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesHsmApi api)
        {
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 });
        }

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesHsmApi table = *(AgesHsmApi*)api;
                foreach (var a in Registry.assets)
                {
                    int r = Register(a.id, Convert.FromBase64String(a.blob), ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] hsm asset {a.id} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
