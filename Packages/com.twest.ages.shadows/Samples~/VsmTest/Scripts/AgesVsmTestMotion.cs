// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Test-scene motion: a spinning caster, a bending bone and a camera on a loop.
// Play mode only; the batch validator moves the same objects itself.
using UnityEngine;

namespace AgesVsmTest
{
    public sealed class AgesVsmTestMotion : MonoBehaviour
    {
        [Tooltip("Degrees per second.")]
        public Vector3 spin;
        [Tooltip("Degrees of back-and-forth bend around the local Z axis.")]
        public float bend;
        [Tooltip("Radius of a horizontal loop around the start point (0 = none).")]
        public float loopRadius;

        Vector3 _position;
        Quaternion _rotation;

        void Start()
        {
            _position = transform.position;
            _rotation = transform.rotation;
        }

        void Update()
        {
            float t = Time.time;
            if (spin != Vector3.zero) transform.rotation = _rotation * Quaternion.Euler(spin * t);
            if (bend != 0) transform.localRotation = Quaternion.Euler(0, 0, Mathf.Sin(t * 2) * bend);
            if (loopRadius > 0) transform.position = _position + new Vector3(Mathf.Sin(t * 0.3f), 0, Mathf.Cos(t * 0.3f) - 1) * loopRadius;
        }
    }
}
