// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>Slots (local pose and tags) that every object of this template advertises.</summary>
    [CreateAssetMenu(menuName = "AGES/Smart Objects/Smart Object Template")]
    [Icon("Packages/com.twest.ages.smartobjects/Editor/Icons/SmartObjectTemplate.png")]
    public sealed class SmartObjectTemplate : ScriptableObject
    {
        [Serializable]
        public struct Slot
        {
            [Tooltip("Position of the slot in the object's local space, in meters.")]
            public Vector3 position;
            [Tooltip("Rotation of the slot in the object's local space, in degrees.")]
            public Vector3 rotation;
            [Tooltip("Tags that describe the slot, which users can filter by.")]
            public string[] tags;
        }

        [Tooltip("Slots that every object of this template advertises.")]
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
