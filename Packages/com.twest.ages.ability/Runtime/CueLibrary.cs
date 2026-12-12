// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Which prefab plays each cue tag. A tag without a handler uses its nearest parent's.</summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Cue Library")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/CueLibrary.png")]
    public sealed class CueLibrary : ScriptableObject
    {
        [Serializable]
        public struct Entry
        {
            [AgesTag("Cue")] public string tag;
            [Tooltip("Component that plays this cue when its tag fires.")]
            public CueHandler handler;
        }

        [Tooltip("List of cue tags and the handlers that respond to them.")]
        public List<Entry> handlers = new List<Entry>();
    }
}
