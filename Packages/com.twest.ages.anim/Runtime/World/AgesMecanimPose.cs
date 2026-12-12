// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>
    /// Mode A: a Mecanim Animator (or anything else that moves the transforms)
    /// supplies the pose; AGES modifiers on the same object then change it, after
    /// the animation pass and before LateUpdate.
    /// </summary>
    [AddComponentMenu("AGES/Animation Core/Mecanim Pose")]
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesMecanimPose.png")]
    public sealed class AgesMecanimPose : AgesCharacter
    {
        public override bool PoseFromTransforms => true;
    }
}
