// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Ages.InputMapping
{
    /// <summary>One thing a player can do ("Jump", "Move"). Mapping contexts bind keys to it.</summary>
    [CreateAssetMenu(menuName = "AGES/Input Mapping/Action", fileName = "InputAction")]
    [UnityEngine.Icon("Packages/com.twest.ages.input/Editor/Icons/AgesInputAsset.png")]
    public sealed class AgesInputAction : ScriptableObject
    {
        [SerializeField, HideInInspector] uint id;

        [Tooltip("Kind of value the action produces: on or off, or a value with one, two or three axes.")]
        public InputValueType valueType = InputValueType.Bool;
        [Tooltip("How several keys mapped to this action combine")]
        public InputAccumulation accumulation = InputAccumulation.HighestAbsolute;
        [Tooltip("Keep the action working while the game is paused.")]
        public bool triggerWhenPaused;
        [Tooltip("Its keys are hidden from lower-priority contexts")]
        public bool consumeInput = true;
        [Tooltip("Its keys can never be remapped over")]
        public bool reserveAllMappings;
        [Tooltip("Changes applied to the input value, in order, such as dead zones or scaling.")]
        [SerializeReference] public List<InputModifierSettings> modifiers = new List<InputModifierSettings>();
        [Tooltip("Conditions that decide when the action fires, such as pressed, held or tapped.")]
        [SerializeReference] public List<InputTriggerSettings> triggers = new List<InputTriggerSettings>();

        /// <summary>The id the library knows this action by.</summary>
        public uint Id
        {
            get
            {
                if (id == 0) id = AssetIds.For(this);
                return id;
            }
        }

        public byte[] Cook()
        {
            var chains = new BlobCooker.Chains();
            var (_, modifierCount) = chains.Add(modifiers);
            var (_, triggerCount) = chains.Add(triggers);
            var stream = new MemoryStream();
            var w = new BinaryWriter(stream);
            w.Write(BlobCooker.ActionMagic);
            w.Write(BlobCooker.Version);
            w.Write((uint)(40 + chains.ByteSize));
            w.Write((int)valueType);
            w.Write((int)accumulation);
            w.Write((triggerWhenPaused ? 1u : 0) | (consumeInput ? 2u : 0) | (reserveAllMappings ? 4u : 0));
            w.Write(modifierCount);
            w.Write(triggerCount);
            w.Write((uint)chains.Curves.Count);
            w.Write(0u);
            chains.Write(w);
            w.Flush();
            return stream.ToArray();
        }

        /// <summary>Every action the chords of <paramref name="list"/> refer to.</summary>
        internal static void CollectChords(List<InputTriggerSettings> list, ICollection<AgesInputAction> into)
        {
            if (list == null) return;
            foreach (var t in list)
                if (t is ChordTrigger c && c.chordAction != null && !into.Contains(c.chordAction))
                {
                    into.Add(c.chordAction);
                    CollectChords(c.chordAction.triggers, into);
                }
        }

#if UNITY_EDITOR
        // The id follows the asset, so a duplicated asset gets its own.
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

    /// <summary>Stable 32-bit ids for assets: from the GUID in the editor, kept in the asset for players.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class AssetIds
    {
        static int s_Runtime;

        public static bool IsAsset(Object o)
        {
#if UNITY_EDITOR
            return UnityEditor.AssetDatabase.Contains(o);
#else
            return false;
#endif
        }

        public static uint For(Object o)
        {
#if UNITY_EDITOR
            string path = UnityEditor.AssetDatabase.GetAssetPath(o);
            if (!string.IsNullOrEmpty(path))
                return Nonzero(AgesCore.NameId(UnityEditor.AssetDatabase.AssetPathToGUID(path)));
#endif
            // Created in code: unique for this run.
            return Nonzero(AgesCore.NameId($"runtime/{o.name}/{++s_Runtime}"));
        }

        static uint Nonzero(uint v) => v == 0 ? 1u : v;
    }
}
