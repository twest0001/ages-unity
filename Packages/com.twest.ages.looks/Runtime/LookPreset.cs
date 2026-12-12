// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Storm;
using UnityEngine;

namespace Ages.Looks
{
    /// <summary>One look: lighting, sky, fog and post-processing numbers for a stage of the storm.</summary>
    [CreateAssetMenu(menuName = "AGES/Storm Looks/Look Preset", fileName = "LookPreset")]
    [AgesDefaultAsset("Storm Looks")]
    [Icon("Packages/com.twest.ages.looks/Editor/Icons/LookPreset.png")]
    [HelpURL("Packages/com.twest.ages.looks/Documentation~/index.md")]
    public sealed class LookPreset : ScriptableObject
    {
        public LookValues values = LookValues.Neutral;

        void Reset() => values = LookValues.Neutral;

        public static LookPreset Create(string name, LookValues v)
        {
            var p = CreateInstance<LookPreset>();
            p.name = name;
            p.values = v;
            return p;
        }
    }

    [Serializable]
    public struct LookSlot
    {
        public StormPhaseKind kind;
        public LookPreset preset;
    }

    /// <summary>Which look goes with which phase kind of a storm.</summary>
    [CreateAssetMenu(menuName = "AGES/Storm Looks/Look Set", fileName = "LookSet")]
    [AgesDefaultAsset("Storm Looks")]
    [Icon("Packages/com.twest.ages.looks/Editor/Icons/LookSet.png")]
    [HelpURL("Packages/com.twest.ages.looks/Documentation~/index.md")]
    public sealed class LookSet : ScriptableObject
    {
        [Tooltip("One look for each kind of phase. A phase kind with no look uses the nearest earlier one, then the neutral look.")]
        public List<LookSlot> slots = new List<LookSlot>();

        public LookPreset Get(StormPhaseKind kind)
        {
            for (int i = 0; i < slots.Count; i++)
                if (slots[i].kind == kind && slots[i].preset != null) return slots[i].preset;
            // Nearest earlier kind with a look.
            for (int k = (int)kind - 1; k >= 0; k--)
                for (int i = 0; i < slots.Count; i++)
                    if ((int)slots[i].kind == k && slots[i].preset != null) return slots[i].preset;
            return null;
        }

        public LookValues ValuesFor(StormPhaseKind kind)
        {
            var p = Get(kind);
            return p != null ? p.values : LookValues.Neutral;
        }

        /// <summary>The values to use for a storm state: the current phase's look blended toward the next one's.</summary>
        public LookValues Blend(in StormState state) =>
            LookValues.Lerp(ValuesFor(state.Kind), ValuesFor(state.NextKind), state.BlendToNext);

        /// <summary>
        /// Like <see cref="Blend(in StormState)"/>, but a look that does not set the sun's angle keeps the scene's own
        /// (<paramref name="sceneElevationDeg"/>, <paramref name="sceneAzimuthDeg"/>), so the sun glides to a look's angle and back.
        /// </summary>
        public LookValues Blend(in StormState state, float sceneElevationDeg, float sceneAzimuthDeg)
        {
            var a = ValuesFor(state.Kind);
            var b = ValuesFor(state.NextKind);
            if (!a.overrideSunAngle) { a.sunElevationDeg = sceneElevationDeg; a.sunAzimuthDeg = sceneAzimuthDeg; }
            if (!b.overrideSunAngle) { b.sunElevationDeg = sceneElevationDeg; b.sunAzimuthDeg = sceneAzimuthDeg; }
            var v = LookValues.Lerp(a, b, state.BlendToNext);
            v.overrideSunAngle = a.overrideSunAngle || b.overrideSunAngle;
            return v;
        }
    }
}
