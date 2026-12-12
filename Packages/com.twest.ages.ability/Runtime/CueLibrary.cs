// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Which prefab plays each cue tag. A tag without a handler uses its nearest parent's.</summary>
    [CreateAssetMenu(menuName = "AGES/Abilities/Cue Library")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/CueLibrary.png")]
    public sealed class CueLibrary : ScriptableObject
    {
        [Serializable]
        public struct Entry
        {
            [AgesTag("Cue")] public string tag;
            public CueHandler handler;
        }

        public List<Entry> handlers = new List<Entry>();
    }
}
