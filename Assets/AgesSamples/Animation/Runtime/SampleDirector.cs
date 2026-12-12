// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>
    /// Scripts one sample scene. Play mode drives it from Update; the video
    /// recorder calls Begin, Tick and AfterStep itself with a world it steps.
    /// </summary>
    public abstract class SampleDirector : MonoBehaviour
    {
        public Camera view;
        [Tooltip("Length of the script before it repeats.")]
        public float seconds = 15f;

        protected AgesAnimationWorld World { get; private set; }
        float _time;

        public void Begin(AgesAnimationWorld world)
        {
            World = world;
            OnBegin();
        }

        protected abstract void OnBegin();
        /// <summary>Before the animation world runs.</summary>
        public abstract void Tick(float time, float dt);
        /// <summary>After it ran: cameras and markers.</summary>
        public virtual void AfterStep(float time, float dt) { }

        void Start()
        {
            if (Application.isPlaying) Begin(AgesAnimationWorld.Instance);
        }

        void Update()
        {
            if (!Application.isPlaying || World == null) return;
            _time = Mathf.Repeat(_time + Time.deltaTime, seconds);
            Tick(_time, Time.deltaTime);
        }

        void LateUpdate()
        {
            if (Application.isPlaying && World != null) AfterStep(_time, Time.deltaTime);
        }
    }
}
