// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Move
{
    /// <summary>
    /// Sits next to an Animator and hands its root motion to a motor instead of
    /// letting the Animator move the transform. The motor adds this automatically.
    /// </summary>
    [AddComponentMenu("AGES/Movement/Root Motion Relay")]
    [RequireComponent(typeof(Animator))]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/Motor.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    public sealed class AgesRootMotionRelay : MonoBehaviour
    {
        [Tooltip("Motor that receives the Animator's root motion.")]
        public AgesCharacterMotor motor;

        void OnAnimatorMove()
        {
            var animator = GetComponent<Animator>();
            if (motor != null && motor.useRootMotion) motor.AddRootMotion(animator.deltaPosition, animator.deltaRotation);
            else animator.ApplyBuiltinRootMotion();
        }
    }
}
