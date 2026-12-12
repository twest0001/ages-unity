// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>Per-bone blend weights, from an AvatarMask or set by hand.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation Core/Bone Mask", fileName = "BoneMask")]
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesBoneMask.png")]
    public sealed class AgesBoneMask : AgesCookedAsset
    {
        public AgesSkeleton skeleton;
        [Tooltip("When set, the weights below are filled from it on cook.")]
        public AvatarMask avatarMask;
        public float[] weights = System.Array.Empty<float>();

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
        }
    }
}
