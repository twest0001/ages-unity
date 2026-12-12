// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>Clip segments with named sections, played on demand into a graph's slot.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation/Montage", fileName = "Montage")]
    public sealed class AgesMontage : AgesCookedAsset
    {
        [Serializable]
        public struct Segment
        {
            public AgesClip clip;
            [Tooltip("Index into Slots.")] public int slot;
            public float startTime;
            public float clipStart;
            public float clipEnd;
            public float rate;
            [Min(1)] public int loops;
        }

        [Serializable]
        public struct Section
        {
            public string name;
            public float startTime;
            [Tooltip("Section played after this one; empty ends the montage.")] public string next;
        }

        [Serializable]
        public struct Event
        {
            public string name;
            public float startTime;
            [Tooltip("Same as the start for an instant event.")] public float endTime;
        }

        public AgesSkeleton skeleton;
        public string group = "DefaultGroup";
        public string[] slots = { "DefaultSlot" };
        public List<Segment> segments = new List<Segment>();
        public List<Section> sections = new List<Section>();
        public List<Event> events = new List<Event>();
        [Min(0f)] public float blendInTime = 0.25f;
        [Min(0f)] public float blendOutTime = 0.25f;
        [Tooltip("Seconds before the end; negative uses the blend out time.")] public float blendOutTriggerTime = -1f;
        public int blendInEase;
        public int blendOutEase;
        public AgesBlendProfile blendInProfile;
        public AgesBlendProfile blendOutProfile;
        public bool rootMotion;
        public bool holdAtEnd;

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
            foreach (var s in segments)
                if (s.clip != null) into.Add(s.clip);
            if (blendInProfile != null) into.Add(blendInProfile);
            if (blendOutProfile != null) into.Add(blendOutProfile);
        }
    }
}
