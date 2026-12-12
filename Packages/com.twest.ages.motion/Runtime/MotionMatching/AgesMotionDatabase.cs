// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Motion
{
    public enum AgesSearchMode
    {
        BruteForce = AgesMotionDefsH.AGES_MM_SEARCH_BRUTE_FORCE,
        PcaKdTree = AgesMotionDefsH.AGES_MM_SEARCH_PCA_KDTREE,
        VpTree = AgesMotionDefsH.AGES_MM_SEARCH_VPTREE,
    }

    public enum AgesMirrorMode
    {
        Original = AgesMotionDefsH.AGES_MM_MIRROR_ORIGINAL,
        Mirrored = AgesMotionDefsH.AGES_MM_MIRROR_MIRRORED,
        Both = AgesMotionDefsH.AGES_MM_MIRROR_BOTH,
    }

    [Serializable]
    public sealed class AgesMotionEntry
    {
        [Tooltip("Clip that motion matching can pick poses from.")]
        public AgesClip clip;
        [Min(0), Tooltip("Both zero = the whole clip.")] public float sampleStart;
        [Tooltip("Time in seconds where the searchable part of the clip ends; with the start at zero too, the whole clip is used.")]
        [Min(0)] public float sampleEnd;
        [Tooltip("Search the original clip, a mirrored copy, or both.")]
        public AgesMirrorMode mirror = AgesMirrorMode.Original;
        [Tooltip("Never picked again while it is already playing.")] public bool disableReselection;
        [Tooltip("Treat as looping even if the clip is not.")] public bool loop;
        [Tooltip("For search filtering; empty = none.")] public string tag;
    }

    /// <summary>The clips motion matching searches, with their schema.</summary>
    [CreateAssetMenu(menuName = "AGES/Motion/Motion Database", fileName = "Motion Database", order = 321)]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesMotionDatabase.png")]
    public sealed class AgesMotionDatabase : AgesCookedAsset
    {
        public AgesMotionSchema schema;
        public List<AgesMotionEntry> entries = new List<AgesMotionEntry>();
        public AgesSearchMode searchMode = AgesSearchMode.PcaKdTree;
        [Min(1)] public int pcaComponents = 4;
        [Min(1)] public int kdtreeLeafSize = 16;
        [Min(1)] public int kdtreeQueryNeighbors = 200;
        [Tooltip("Negative favours staying in the current clip.")] public float continuingPoseCostBias = -0.01f;
        public float baseCostBias;
        public float loopingCostBias = -0.005f;

        // Filled by the cooker, shown in the inspector and the database window.
        [SerializeField, HideInInspector] int m_PoseCount;
        [SerializeField, HideInInspector] int m_FeatureDimensions;
        [SerializeField, HideInInspector] long m_IndexBytes;

        public int PoseCount => m_PoseCount;
        public int FeatureDimensions => m_FeatureDimensions;
        public long IndexBytes => m_IndexBytes;

        public void SetInfo(int poses, int dimensions, long indexBytes)
        {
            m_PoseCount = poses;
            m_FeatureDimensions = dimensions;
            m_IndexBytes = indexBytes;
        }

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (schema != null) into.Add(schema);
            foreach (var e in entries)
                if (e.clip != null && !into.Contains(e.clip)) into.Add(e.clip);
        }
    }
}
