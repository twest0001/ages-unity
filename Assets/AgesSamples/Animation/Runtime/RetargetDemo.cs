// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Ages.Retarget;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>The small rig plays walk, jog and run; the tall A-pose rig copies it live.</summary>
    public sealed class RetargetDemo : SampleDirector
    {
        public AgesAnimator source;
        public AgesRetargetRuntime target;
        public AgesClip[] clips;
        int _clip;

        protected override void OnBegin()
        {
            // The scene's references can come up empty when its prefab instance is rebuilt: find them.
            if (source == null) source = FindAnyObjectByType<AgesAnimator>();
            if (target == null) target = FindAnyObjectByType<AgesRetargetRuntime>(FindObjectsInactive.Include);
            if (source == null || target == null || clips == null || clips.Length == 0)
            {
                Debug.LogError($"[ages] RetargetDemo: source {(source == null ? "missing" : "ok")}, target {(target == null ? "missing" : "ok")}, clips {(clips == null ? "missing" : clips.Length.ToString())}", this);
                return;
            }
            source.Join(World);
            target.Join(World);
            _clip = 0;
            source.Play(clips[0], blendTime: 0);
        }

        public override void Tick(float time, float dt)
        {
            if (source == null || clips == null || clips.Length == 0) return;
            int clip = Mathf.FloorToInt(time / (seconds / clips.Length)) % clips.Length;
            if (clip == _clip) return;
            _clip = clip;
            source.Play(clips[clip], blendTime: 0.3f);
        }
    }
}
