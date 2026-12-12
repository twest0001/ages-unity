// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>The smart-object view of the shared <see cref="TagRegistry"/>.</summary>
    public static class TagRegistryExtensions
    {
        /// <summary>Definitions with every parent before its children, as tags_define requires.</summary>
        public static AgesSobjTagDef[] Definitions(this TagRegistry registry)
        {
            var known = new Dictionary<string, TagRegistry.Tag>();
            foreach (var t in registry.tags)
                if (!string.IsNullOrEmpty(t.name)) known[t.name] = t;
            var result = new List<AgesSobjTagDef>();
            var done = new HashSet<string>();
            var open = new HashSet<string>();

            void Add(string name)
            {
                if (done.Contains(name)) return;
                if (!open.Add(name)) throw new InvalidOperationException($"tag '{name}' is its own ancestor");
                string parent = known.TryGetValue(name, out var tag) ? tag.parent : "";
                if (!string.IsNullOrEmpty(parent)) Add(parent);
                done.Add(name);
                result.Add(new AgesSobjTagDef
                {
                    id = AgesCore.TagId(name),
                    parent_id = string.IsNullOrEmpty(parent) ? 0 : AgesCore.TagId(parent),
                });
            }
            foreach (var t in registry.tags)
                if (!string.IsNullOrEmpty(t.name)) Add(t.name);
            return result.ToArray();
        }
    }

    /// <summary>Slots (local pose and tags) that every object of this template advertises.</summary>
    [CreateAssetMenu(menuName = "AGES/Smart Objects/Smart Object Template")]
    [Icon("Packages/com.twest.ages.smartobjects/Editor/Icons/SmartObjectTemplate.png")]
    public sealed class SmartObjectTemplate : ScriptableObject
    {
        [Serializable]
        public struct Slot
        {
            public Vector3 position;
            public Vector3 rotation;
            public string[] tags;
        }

        public List<Slot> slots = new List<Slot>();
        [SerializeField, HideInInspector] ulong id;

        /// <summary>The host-chosen template id: stable for an asset, random for a runtime instance.</summary>
        public ulong Id
        {
            get
            {
                if (id == 0) id = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
            // Set one for content built in code: the id is part of the library's
            // saved state, so a random one would differ from run to run.
            set => id = value;
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (string.IsNullOrEmpty(path)) return;
            var guid = new GUID128(UnityEditor.AssetDatabase.AssetPathToGUID(path));
            if (id != guid.Folded)
            {
                id = guid.Folded; // a duplicated asset gets its own id
                UnityEditor.EditorUtility.SetDirty(this);
            }
        }

        readonly struct GUID128
        {
            public readonly ulong Folded;
            public GUID128(string hex) =>
                Folded = hex.Length == 32
                    ? (Convert.ToUInt64(hex.Substring(0, 16), 16) ^ Convert.ToUInt64(hex.Substring(16), 16)) | 1UL
                    : 1UL;
        }
#endif

        public Sobj.TemplateData ToData()
        {
            if (slots.Count == 0 || slots.Count > AgesSobjH.AGES_SOBJ_MAX_SLOTS)
                throw new InvalidOperationException($"template '{name}' needs 1..{AgesSobjH.AGES_SOBJ_MAX_SLOTS} slots, has {slots.Count}");
            var data = new Sobj.TemplateData { id = Id, slots = new Sobj.AgesSlotData[slots.Count] };
            for (int i = 0; i < slots.Count; i++)
                data.slots[i] = new Sobj.AgesSlotData
                {
                    position = slots[i].position,
                    rotation = Quaternion.Euler(slots[i].rotation),
                    tags = Sobj.TagIds(slots[i].tags),
                };
            return data;
        }
    }
}
