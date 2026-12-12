// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Ages.InputMapping
{
    /// <summary>One key bound to one action.</summary>
    [Serializable]
    public sealed class InputKeyMapping
    {
        [Tooltip("Action this key triggers.")]
        public AgesInputAction action;
        [Tooltip("Key catalog path such as keyboard/w or gamepad/leftStick; 'any' for any key")]
        public string key = "";
        [Tooltip("Name players rebind this mapping by; empty = not remappable")]
        public string mappableName = "";
        [Tooltip("Changes applied to this key's value, after the action's own changes.")]
        [SerializeReference] public List<InputModifierSettings> modifiers = new List<InputModifierSettings>();
        [Tooltip("Conditions on this key that decide when the action fires.")]
        [SerializeReference] public List<InputTriggerSettings> triggers = new List<InputTriggerSettings>();
    }

    /// <summary>The mappings used while a key profile is active, instead of the default ones.</summary>
    [Serializable]
    public sealed class InputKeyProfile
    {
        [Tooltip("Name of the key profile; its mappings replace the defaults while the profile is active.")]
        public string profile = "";
        [Tooltip("Mappings used while this profile is active.")]
        public List<InputKeyMapping> mappings = new List<InputKeyMapping>();
    }

    /// <summary>A set of mappings added to a player at a priority.</summary>
    [CreateAssetMenu(menuName = "AGES/Input Mapping/Mapping Context", fileName = "InputContext")]
    [Ages.EditorKit.AgesDefaultAsset("Input")]
    [UnityEngine.Icon("Packages/com.twest.ages.input/Editor/Icons/AgesInputAsset.png")]
    public sealed class AgesInputContext : ScriptableObject
    {
        [SerializeField, HideInInspector] uint id;

        [Tooltip("Default key mappings of this context.")]
        public List<InputKeyMapping> mappings = new List<InputKeyMapping>();
        [Tooltip("Alternative sets of mappings that replace the defaults when a profile is active.")]
        public List<InputKeyProfile> profiles = new List<InputKeyProfile>();
        [Tooltip("Added N times, removed on the Nth remove")]
        public bool countRegistrations;
        [Tooltip("Skip this context unless its compiled tag query matches the player's input mode")]
        public bool filterByInputMode;
        [SerializeField, HideInInspector] byte[] modeQuery = Array.Empty<byte>();

        public uint Id
        {
            get
            {
                if (id == 0) id = AssetIds.For(this);
                return id;
            }
        }

        /// <summary>A compiled tag query of the "tags" system; empty matches every mode.</summary>
        public void SetModeQuery(byte[] compiled) => modeQuery = compiled ?? Array.Empty<byte>();

        /// <summary>Every mapping of every profile.</summary>
        public IEnumerable<InputKeyMapping> AllMappings()
        {
            foreach (var m in mappings)
                yield return m;
            foreach (var p in profiles)
                foreach (var m in p.mappings)
                    yield return m;
        }

        /// <summary>The actions that must be registered before this context.</summary>
        internal List<AgesInputAction> Actions()
        {
            var actions = new List<AgesInputAction>();
            foreach (var m in AllMappings())
            {
                if (m.action == null) continue;
                if (!actions.Contains(m.action)) actions.Add(m.action);
                AgesInputAction.CollectChords(m.action.triggers, actions);
                AgesInputAction.CollectChords(m.triggers, actions);
            }
            return actions;
        }

        public byte[] Cook()
        {
            var chains = new BlobCooker.Chains();
            var rows = new List<(InputKeyMapping m, (uint first, uint count) mods, (uint first, uint count) trigs)>();
            var ranges = new List<(uint id, uint first, uint count)>();

            void AddProfile(uint profileId, List<InputKeyMapping> list)
            {
                int first = rows.Count;
                foreach (var m in list)
                    if (m != null && m.action != null)
                        rows.Add((m, chains.Add(m.modifiers), chains.Add(m.triggers)));
                ranges.Add((profileId, (uint)first, (uint)(rows.Count - first)));
            }

            AddProfile(0, mappings);
            foreach (var p in profiles)
                if (!string.IsNullOrEmpty(p.profile))
                    AddProfile(AgesCore.NameId(p.profile), p.mappings);

            int query = modeQuery?.Length ?? 0;
            int padded = (query + 3) & ~3;
            var stream = new MemoryStream();
            var w = new BinaryWriter(stream);
            w.Write(BlobCooker.ContextMagic);
            w.Write(BlobCooker.Version);
            w.Write((uint)(40 + ranges.Count * 16 + rows.Count * 32 + chains.ByteSize + padded));
            w.Write((countRegistrations ? 1u : 0) | (filterByInputMode ? 2u : 0));
            w.Write((uint)ranges.Count);
            w.Write((uint)rows.Count);
            w.Write((uint)chains.Modifiers.Count);
            w.Write((uint)chains.Triggers.Count);
            w.Write((uint)chains.Curves.Count);
            w.Write((uint)query);
            foreach (var r in ranges)
            {
                w.Write(r.id); w.Write(r.first); w.Write(r.count); w.Write(0u);
            }
            foreach (var row in rows)
            {
                w.Write(row.m.action.Id);
                w.Write(InputKeys.Id(row.m.key));
                w.Write(string.IsNullOrEmpty(row.m.mappableName) ? 0u : AgesCore.NameId(row.m.mappableName));
                w.Write(row.mods.first); w.Write(row.mods.count);
                w.Write(row.trigs.first); w.Write(row.trigs.count);
                w.Write(0u);
            }
            chains.Write(w);
            if (query > 0) w.Write(modeQuery);
            for (int i = query; i < padded; i++) w.Write((byte)0);
            w.Flush();
            return stream.ToArray();
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            uint wanted = AssetIds.For(this);
            if (AssetIds.IsAsset(this) && id != wanted)
            {
                id = wanted;
                UnityEditor.EditorUtility.SetDirty(this);
            }
            // Native calls are not allowed during OnValidate itself.
            UnityEditor.EditorApplication.delayCall += () =>
            {
                if (this != null) AgesInputSystem.AssetChanged(this);
            };
        }
#endif
    }
}
