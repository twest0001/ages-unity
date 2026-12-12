// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Motion
{
    /// <summary>
    /// Put this on an Animator state whose incoming transitions are zero seconds
    /// long: entering it asks the character's AgesInertialization to blend.
    /// </summary>
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesInertializeOnEnter.png")]
    public sealed class AgesInertializeOnEnter : StateMachineBehaviour
    {
        [Tooltip("Seconds; negative = the component's default.")]
        public float duration = -1f;
        [Tooltip("Where the difference between the old and new pose is measured: local, world, or world rotation only.")]
        public AgesInertialSpace space = AgesInertialSpace.Local;

        public override void OnStateEnter(Animator animator, AnimatorStateInfo stateInfo, int layerIndex)
        {
            if (animator.TryGetComponent(out AgesInertialization inertialization))
                inertialization.Request(duration, space, "state");
        }
    }
}
