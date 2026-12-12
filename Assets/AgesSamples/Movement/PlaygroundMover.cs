// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>
    /// A platform that moves as a function of simulation time. The root carries the
    /// collider and the Motion Body; the visual child is smoothed between ticks.
    /// </summary>
    public sealed class PlaygroundMover : MonoBehaviour
    {
        public enum Path { Elevator, Shuttle, Disc }

        public Path path;
        public float amplitude = 2f;
        public float period = 6f;
        public Transform visual;
        [SerializeField] Vector3 restPosition;
        [SerializeField] Quaternion restRotation = Quaternion.identity;

        public void SetRest()
        {
            restPosition = transform.position;
            restRotation = transform.rotation;
        }

        void Pose(float t, out Vector3 position, out Quaternion rotation)
        {
            float phase = t / period * Mathf.PI * 2f;
            position = restPosition;
            rotation = restRotation;
            if (path == Path.Elevator) position.y += amplitude * 0.5f * (1f - Mathf.Cos(phase));
            else if (path == Path.Shuttle) position.x += amplitude * Mathf.Sin(phase);
            else rotation = Quaternion.Euler(0, t / period * 360f, 0) * restRotation;
        }

        /// <summary>Move the collider to where it is at simulation time t (before the tick).</summary>
        public void Simulate(float t)
        {
            Pose(t, out var p, out var r);
            transform.SetPositionAndRotation(p, r);
        }

        public void Present(float t)
        {
            if (visual == null) return;
            Pose(t, out var p, out var r);
            visual.SetPositionAndRotation(p, r);
        }
    }
}
