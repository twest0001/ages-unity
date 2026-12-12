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
}
