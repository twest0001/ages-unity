// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Anim
{
    [Serializable]
    public struct AgesRestPose
    {
        [Tooltip("Bone position relative to its parent, in meters.")]
        public Vector3 position;
        [Tooltip("Bone rotation relative to its parent.")]
        public Quaternion rotation;
        [Tooltip("Bone scale relative to its parent; 1 keeps the original size.")]
        public Vector3 scale;
    }

    /// <summary>
    /// Bones in topological order. Bone 0 is always the character root (the
    /// Animator's GameObject, path ""): it holds root motion in cooked clips and is
    /// never written to a transform. MODEL space is that GameObject's space.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Animation Core/Skeleton", fileName = "Skeleton")]
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesSkeleton.png")]
    public sealed class AgesSkeleton : AgesCookedAsset
    {
        [Tooltip("Model prefab or hierarchy root (the GameObject that has the Animator).")]
        public GameObject source;
        [Tooltip("Humanoid avatar: its T-pose is the reference pose. Optional for Generic rigs.")]
        public Avatar avatar;

        [HideInInspector] public string[] boneNames = Array.Empty<string>();
        [HideInInspector] public string[] bonePaths = Array.Empty<string>();
        [HideInInspector] public int[] parents = Array.Empty<int>();
        [HideInInspector] public AgesRestPose[] restPose = Array.Empty<AgesRestPose>();

        public int BoneCount => boneNames.Length;

        public int FindBone(string boneName) => Array.IndexOf(boneNames, boneName);

        /// <summary>
        /// This skeleton's bones under `root`, by path, else by unique name. Index 0
        /// is `root` itself; a bone that is not found is null.
        /// </summary>
        public Transform[] Bind(Transform root)
        {
            var result = new Transform[BoneCount];
            Dictionary<string, Transform> byName = null;
            for (int i = 0; i < result.Length; i++)
            {
                if (i == 0) { result[0] = root; continue; }
                var t = root.Find(bonePaths[i]);
                if (t == null)
                {
                    if (byName == null)
                    {
                        byName = new Dictionary<string, Transform>();
                        foreach (var child in root.GetComponentsInChildren<Transform>(true))
                            byName.TryAdd(child.name, child);
                    }
                    byName.TryGetValue(boneNames[i], out t);
                }
                result[i] = t;
            }
            return result;
        }
    }
}
