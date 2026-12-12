// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Motion;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>
    /// Two Mecanim characters make the same zero-length transitions between idle,
    /// walk and run; one of them has AGES inertialization.
    /// </summary>
    public sealed class InertializationDemo : SampleDirector
    {
        public Animator plain, smoothed;
        public AgesInertialization inertialization;
        public float interval = 1.5f;
        public float blend = 0.3f;

        static readonly string[] States = { "Idle", "Walk", "Idle", "Run" };
        int _state;

        protected override void OnBegin()
        {
            if (!Application.isPlaying)
            {
                plain.Rebind();
                smoothed.Rebind();
            }
            inertialization.Attach(World);
            _state = 0;
        }

        public override void Tick(float time, float dt)
        {
            int state = Mathf.FloorToInt(time / interval) % States.Length;
            if (state != _state)
            {
                _state = state;
                plain.SetTrigger(States[state]);
                smoothed.SetTrigger(States[state]);
                inertialization.Request(blend);
            }
            if (Application.isPlaying) return;
            plain.Update(dt);
            smoothed.Update(dt);
        }
    }
}
