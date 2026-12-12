// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>Per-bone factors that change how fast each bone takes part in a transition.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation/Blend Profile", fileName = "BlendProfile")]
    public sealed class AgesBlendProfile : AgesCookedAsset
    {
        public enum Mode { Time = 0, Weight = 1 }

        [Serializable]
        public struct Entry
        {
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
