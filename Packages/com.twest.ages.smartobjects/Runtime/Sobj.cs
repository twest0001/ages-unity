// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>What Burst jobs read to call ages_sobj.</summary>
    public static class SobjShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesSobjApi>> Slot = SharedStatic<ApiSlot<AgesSobjApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The sobj system: its handle and the templates registered with the library.
    /// Templates are host assets: they are not in the state blob, so they are
    /// registered again into every new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class Sobj
    {
        public const string Name = "sobj";

        static SystemHandle<AgesSobjApi> s_Handle;
        // Templates known to be in the loaded library, so each is sent only once.
        static readonly Dictionary<ulong, string> s_Live = new Dictionary<ulong, string>();

        public static SystemHandle<AgesSobjApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesSobjApi>(Name, "com.twest.ages.smartobjects", AgesSobjH.AGES_SOBJ_API_MAJOR, SobjShared.Slot);
                    s_Handle.Closed += s_Live.Clear;
                    HotSwap.Add(new Templates());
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

        /// <summary>Attach to the loaded library, or load it (from `path` if given).</summary>
        public static SystemHandle<AgesSobjApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        // ---- templates ----------------------------------------------------

        [Serializable]
        public class TemplateData
        {
            public ulong id;
            public AgesSlotData[] slots;
        }

        [Serializable]
        public struct AgesSlotData
        {
            public Vector3 position;
            public Quaternion rotation;
            public uint[] tags;
        }

        [Serializable]
        class Store { public List<TemplateData> templates = new List<TemplateData>(); }

        static Store s_Store;
        const string StoreKey = "Ages.Sobj.Templates";

        static Store Registry
        {
            get
            {
                if (s_Store != null) return s_Store;
#if UNITY_EDITOR
                // Survives a script reload, so a swap right after one still has the assets.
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

        public static void RegisterTemplate(TemplateData data)
        {
            string json = JsonUtility.ToJson(data);
            if (s_Live.TryGetValue(data.id, out var live) && live == json) return;
            Handle.Complete();
            AgesCore.Check(Register(data, Handle.Context, ref Handle.Api), "template_register");
            s_Live[data.id] = json;
            int i = Registry.templates.FindIndex(t => t.id == data.id);
            if (i < 0) Registry.templates.Add(data);
            else Registry.templates[i] = data;
            SaveRegistry();
        }

        /// <summary>Forget host-side copies, e.g. after closing the library.</summary>
        public static void ForgetTemplates()
        {
            Registry.templates.Clear();
            s_Live.Clear();
            SaveRegistry();
        }

        public static AgesSobjTags Tags(uint[] ids)
        {
            var t = new AgesSobjTags();
            if (ids == null) return t;
            if (ids.Length > AgesSobjH.AGES_SOBJ_MAX_TAGS)
                throw new ArgumentException($"at most {AgesSobjH.AGES_SOBJ_MAX_TAGS} tags per list, got {ids.Length}");
            t.count = (uint)ids.Length;
            for (int i = 0; i < ids.Length; i++) t.ids[i] = ids[i];
            return t;
        }

        public static uint[] TagIds(IReadOnlyList<string> names)
        {
            if (names == null) return Array.Empty<uint>();
            var ids = new uint[names.Count];
            for (int i = 0; i < ids.Length; i++) ids[i] = AgesCore.TagId(names[i]);
            return ids;
        }

        public static AgesTransform Pose(Vector3 position, Quaternion rotation) => new AgesTransform
        {
            rot = new AgesQuat { x = rotation.x, y = rotation.y, z = rotation.z, w = rotation.w },
            pos = new AgesVec3 { x = position.x, y = position.y, z = position.z },
            scale = new AgesVec3 { x = 1, y = 1, z = 1 },
        };

        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 Vec(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        static int Register(TemplateData data, void* ctx, ref AgesSobjApi api)
        {
            var slots = new AgesSobjSlotDesc[data.slots.Length];
            for (int i = 0; i < slots.Length; i++)
                slots[i] = new AgesSobjSlotDesc
                {
                    local = Pose(data.slots[i].position, data.slots[i].rotation),
                    tags = Tags(data.slots[i].tags),
                };
            fixed (AgesSobjSlotDesc* p = slots)
            {
                var desc = new AgesSobjTemplateDesc
                {
                    size = (uint)sizeof(AgesSobjTemplateDesc),
                    version = AgesSobjH.AGES_SOBJ_TEMPLATE_DESC_VERSION,
                    slot_count = (uint)slots.Length,
                    slots = p,
                };
                return api.template_register(ctx, data.id, &desc);
            }
        }

        sealed class Templates : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesSobjApi table = *(AgesSobjApi*)api;
                foreach (var t in Registry.templates)
                {
                    int r = Register(t, ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] sobj template {t.id} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
