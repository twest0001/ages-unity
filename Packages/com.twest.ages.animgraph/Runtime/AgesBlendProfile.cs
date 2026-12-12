// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>Per-bone factors that change how fast each bone takes part in a transition.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation Graph/Blend Profile", fileName = "BlendProfile")]
    [UnityEngine.Icon("Packages/com.twest.ages.animgraph/Editor/Icons/AgesAnimgraphAsset.png")]
    public sealed class AgesBlendProfile : AgesCookedAsset
    {
        public enum Mode { Time = 0, Weight = 1 }

        [Serializable]
        public struct Entry
        {
            [Tooltip("Bone this factor applies to.")]
            public string bone;
            [Min(0.001f)] public float factor;
        }

        public AgesSkeleton skeleton;
        public Mode mode;
        public List<Entry> entries = new List<Entry>();

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
        }
    }
}
