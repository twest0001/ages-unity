// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Motion;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>
    /// One motion-matched character follows a scripted stick: starts, walk, run,
    /// turns and stops. The dots are the trajectory the search is matching.
    /// </summary>
    public sealed class MotionMatchingDemo : SampleDirector
    {
        public AgesMotionMatcher character;
        public Transform[] dots;
        public Vector3 cameraOffset = new Vector3(4.5f, 3.2f, 4.5f);

        // Until this many seconds: speed (m/s) and heading (degrees).
        static readonly Vector3[] Stick =
        {
            new Vector3(1f, 0f, 0f), new Vector3(4f, 1.5f, 0f), new Vector3(6.5f, 4.5f, 0f), new Vector3(9f, 1.5f, 90f),
            new Vector3(11f, 1.5f, 180f), new Vector3(13f, 3f, 270f), new Vector3(15f, 4.5f, 225f), new Vector3(16.5f, 1.5f, 45f),
            new Vector3(18f, 0f, 45f),
        };

        protected override void OnBegin() => character.Join(World);

        public override void Tick(float time, float dt)
        {
            var step = Stick[Stick.Length - 1];
            foreach (var s in Stick)
                if (time < s.x)
                {
                    step = s;
                    break;
                }
            var facing = Quaternion.Euler(0, step.z, 0);
            character.SetInput(facing * Vector3.forward * step.y, facing);
        }

        public override void AfterStep(float time, float dt)
        {
            var at = character.transform.position;
            var wanted = at + cameraOffset;
            view.transform.position = time <= dt ? wanted : Vector3.Lerp(view.transform.position, wanted, 1f - Mathf.Exp(-4f * dt));
            view.transform.rotation = Quaternion.LookRotation(at + Vector3.up * 0.8f - view.transform.position);
            int dot = 0;
            foreach (var sample in character.Trajectory)
            {
                if (sample.time <= 0.001f || dot >= dots.Length) continue;
                dots[dot++].position = new Vector3(sample.position.x, 0.05f, sample.position.z);
            }
            while (dot < dots.Length) dots[dot++].position = new Vector3(0, -10f, 0);
        }
    }
}
