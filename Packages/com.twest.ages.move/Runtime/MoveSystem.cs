// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Move
{
    /// <summary>What Burst jobs read to call ages_move.</summary>
    public static class MoveShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesMoveApi>> Slot = SharedStatic<ApiSlot<AgesMoveApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The move system: its handle and the movement-set blobs registered with the
    /// library. Sets are not in the state blob, so they are registered again into
    /// every new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class MoveSystem
    {
        public const string Name = "move";
        public const string Package = "com.twest.ages.move";

        static SystemHandle<AgesMoveApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Live = new Dictionary<ulong, byte[]>();

        public static SystemHandle<AgesMoveApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesMoveApi>(Name, Package, AgesMoveH.AGES_MOVE_API_MAJOR, MoveShared.Slot);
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

        public static SystemHandle<AgesMoveApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        // ------------------------------------------------------------------ defaults

        /// <summary>The library's 5.9 defaults for a settings struct, in host units and radians.</summary>
        public static T Defaults<T>(int kind) where T : unmanaged
        {
            Open();
            T value = default;
            *(uint*)&value = (uint)sizeof(T);
            ((uint*)&value)[1] = AgesMoveDefsH.AGES_MOVE_DEFS_VERSION;
            AgesCore.Check(Handle.Api.settings_default(Handle.Context, kind, &value), $"settings_default({kind})");
            return value;
        }

        // ------------------------------------------------------------------ assets

        [Serializable]
        class Entry
        {
            [Tooltip("Identifier of the saved movement asset.")]
            public ulong id;
            [Tooltip("Saved movement asset data stored as base64 text.")]
            public string blob; // base64
        }

        [Serializable]
        class Store { public List<Entry> assets = new List<Entry>(); }

        static Store s_Store;
        const string StoreKey = "Ages.Move.Assets";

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

        /// <summary>Registers (or replaces) a cooked movement set under a host id. MAIN.</summary>
        public static void RegisterAsset(ulong id, byte[] blob)
        {
            Open();
            if (s_Live.TryGetValue(id, out var live) && Same(live, blob)) return;
            Handle.Complete();
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "asset_register");
            s_Live[id] = blob;
            var entry = new Entry { id = id, blob = Convert.ToBase64String(blob) };
            int i = Registry.assets.FindIndex(a => a.id == id);
            if (i < 0) Registry.assets.Add(entry);
            else Registry.assets[i] = entry;
            SaveRegistry();
        }

        static bool Same(byte[] a, byte[] b)
        {
            if (a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++)
                if (a[i] != b[i]) return false;
            return true;
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesMoveApi api)
        {
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 });
        }

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesMoveApi table = *(AgesMoveApi*)api;
                foreach (var a in Registry.assets)
                {
                    int r = Register(a.id, Convert.FromBase64String(a.blob), ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] movement set {a.id:x} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }

    /// <summary>Unity ↔ AGES value conversions. Host units are Unity's (metres, Y up).</summary>
    public static class AgesMoveConvert
    {
        public static AgesVec3 ToAges(this Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(this AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToAges(this Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion ToUnity(this AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);

        /// <summary>FNV-1a of a name; 0 for an empty name ("none").</summary>
        public static uint Name(string s) => string.IsNullOrEmpty(s) ? 0u : AgesCore.NameId(s);

        /// <summary>Case-insensitive tag id; 0 for an empty tag.</summary>
        public static uint TagOf(string s) => string.IsNullOrEmpty(s) ? 0u : AgesCore.TagId(s);

        public static unsafe AgesTagSet Tags(IReadOnlyList<string> tags)
        {
            var set = default(AgesTagSet);
            if (tags == null) return set;
            for (int i = 0; i < tags.Count && set.count < 7; i++)
                if (!string.IsNullOrEmpty(tags[i]))
                    set.ids[set.count++] = AgesCore.TagId(tags[i]);
            return set;
        }
    }
}
