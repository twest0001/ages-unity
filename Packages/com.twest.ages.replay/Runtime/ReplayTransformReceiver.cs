// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// For proxies whose recorded motion should drive animation: derives velocity from
    /// the transform the player applies and optionally feeds an Animator float.
    /// </summary>
    [AddComponentMenu("AGES/Replay/Replay Transform Receiver")]
    [DefaultExecutionOrder(500)] // after the player has applied the transforms
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayProxy.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayTransformReceiver : MonoBehaviour
    {
        [Tooltip("Animator that receives the planar speed value.")]
        public Animator animator;
        [Tooltip("Animator float that gets the planar speed in m/s; empty: none.")]
        public string speedParameter = "Speed";
        [Tooltip("A jump longer than this is a seek or a teleport and counts as no motion (m).")]
        public float maxStep = 3f;
        [Tooltip("How quickly the speed follows; 0: immediately.")]
        public float smoothing = 12f;

        Vector3 _last;
        bool _has;

        /// <summary>World velocity of the proxy in replay time (m/s).</summary>
        public Vector3 Velocity { get; private set; }
        public float Speed => new Vector2(Velocity.x, Velocity.z).magnitude;

        void OnEnable()
        {
            _has = false;
            Velocity = Vector3.zero;
        }

        void LateUpdate() => Sample(Time.deltaTime);

        public void Sample(float dt)
        {
            var position = transform.position;
            var step = position - _last;
            _last = position;
            if (!_has)
            {
                _has = true;
                return;
            }
            if (dt <= 0) return;
            var velocity = step.magnitude > maxStep ? Vector3.zero : step / dt;
            Velocity = smoothing <= 0 ? velocity : Vector3.Lerp(Velocity, velocity, 1f - Mathf.Exp(-smoothing * dt));
            if (animator != null && !string.IsNullOrEmpty(speedParameter)) animator.SetFloat(speedParameter, Speed);
        }
    }
}
