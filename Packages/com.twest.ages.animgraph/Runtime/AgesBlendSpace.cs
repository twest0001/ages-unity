// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>Clips placed on one or two axes and blended by an input point.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation/Blend Space", fileName = "BlendSpace")]
    public sealed class AgesBlendSpace : AgesCookedAsset
    {
        [Serializable]
        public struct Axis
        {
            public string label;
            public float min;
            public float max;
            [Min(0f)] public float smoothingTime;
            [Min(0f)] public float snapDivisions;
            public bool wrap;
        }

        [Serializable]
        public struct Sample
        {
            public AgesClip clip;
            public Vector2 position;
            [Min(0f)] public float rate;
        }

        public AgesSkeleton skeleton;
        [Range(1, 2)] public int dimensions = 2;
        public bool aimOffset;
        public Axis axisX = new Axis { label = "Direction", min = -180f, max = 180f, wrap = true };
        public Axis axisY = new Axis { label = "Speed", min = 0f, max = 600f };
        [Min(0f)] public float weightSpeed;
        public List<Sample> samples = new List<Sample>();

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
            foreach (var s in samples)
                if (s.clip != null) into.Add(s.clip);
        }
    }
}
