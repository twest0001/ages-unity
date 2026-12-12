// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    public enum LaneDirection { None = 0, Forward = 1, Backward = 2 }

    /// <summary>Cross-section of a street: lanes from right to left, facing along the shape.</summary>
    [CreateAssetMenu(menuName = "AGES/Crowd/Lane Profile")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdAsset.png")]
    public sealed class LaneProfile : ScriptableObject
    {
        [Serializable]
        public struct Lane
        {
            [Min(0.01f)] public float width;
            [Tooltip("Direction agents walk this lane relative to the shape: none, forward, or backward.")]
            public LaneDirection direction;
            [Tooltip("Tag bit mask. Agent types filter on it.")] public uint tags;
        }

        public List<Lane> lanes = new List<Lane>
        {
            new Lane { width = 1.5f, direction = LaneDirection.Forward, tags = 1 },
            new Lane { width = 1.5f, direction = LaneDirection.Backward, tags = 1 },
        };
    }
}
