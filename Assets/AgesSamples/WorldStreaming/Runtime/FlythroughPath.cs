// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Samples.WorldStreaming
{
    /// <summary>
    /// Flies the object round a closed circle. The position is a function of time
    /// alone, so a fixed-step run is repeatable.
    /// </summary>
    [AddComponentMenu("AGES/Samples/World Streaming/Flythrough Path")]
    public sealed class FlythroughPath : MonoBehaviour
    {
        public Vector3 centre;
        [Min(1f)] public float radius = 700f;
        [Min(0f), Tooltip("Metres per second.")] public float speed = 30f;
        public float height = 5f;

        float _time;

        public float Length => 2f * Mathf.PI * radius;

        public Vector3 PositionAt(float time)
        {
            float angle = time * speed / radius;
            return centre + new Vector3(radius * Mathf.Cos(angle), height, radius * Mathf.Sin(angle));
        }

        public void Apply(float time)
        {
            float angle = time * speed / radius;
            transform.SetPositionAndRotation(
                PositionAt(time), Quaternion.LookRotation(new Vector3(-Mathf.Sin(angle), 0f, Mathf.Cos(angle))));
        }

        void Update()
        {
            _time += Time.deltaTime;
            Apply(_time);
        }
    }
}
