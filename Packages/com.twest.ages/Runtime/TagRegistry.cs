// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages
{
    /// <summary>The project's tag hierarchy, shared by every AGES system.</summary>
    [CreateAssetMenu(menuName = "AGES/Tag Registry")]
    [Icon("Packages/com.twest.ages/Editor/Icons/TagRegistry.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class TagRegistry : ScriptableObject
    {
        [Serializable]
        public struct Tag
        {
            public string name;
            [Tooltip("Empty for a root tag. A query for the parent also matches this tag.")]
            public string parent;
            [Tooltip("Gets one of the lowest network indexes, so it is shorter on the wire.")]
            public bool commonReplicated;
            public string comment;
        }

        public List<Tag> tags = new List<Tag>();

        [Tooltip("Cue tags live under this tag.")]
        public string cueRoot = "Cue";

        /// <summary>Raised after the inspector or an importer changes a registry, so cooked data can rebuild.</summary>
        public static event Action<TagRegistry> Changed;
        public void NotifyChanged() => Changed?.Invoke(this);

        void OnValidate() => NotifyChanged();
    }
}
