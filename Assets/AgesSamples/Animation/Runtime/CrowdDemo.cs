// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.Motion;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>A few hundred native players, switching clips with inertialization.</summary>
    public sealed class CrowdDemo : SampleDirector
    {
        public AgesAnimator prefab;
        public AgesClip[] clips;
        public int count = 300;

        readonly List<AgesAnimator> _crowd = new List<AgesAnimator>();
        readonly List<AgesInertialization> _blends = new List<AgesInertialization>();
        int _frame;

        protected override void OnBegin()
        {
            _crowd.Clear();
            _blends.Clear();
            int columns = Mathf.CeilToInt(Mathf.Sqrt(count * 1.6f));
            for (int i = 0; i < count; i++)
            {
                var at = new Vector3((i % columns - columns * 0.5f) * 1.2f, 0, (i / columns) * -1.6f);
                var animator = Instantiate(prefab, at, Quaternion.identity, transform);
                animator.rootMotion = AgesRootMotionTarget.None;
                animator.Join(World);
                animator.Play(clips[i % clips.Length], blendTime: 0, startTime: i % 23 * 0.047f);
                var blend = animator.gameObject.AddComponent<AgesInertialization>();
                blend.Attach(World);
                _crowd.Add(animator);
                _blends.Add(blend);
            }
        }

        public override void Tick(float time, float dt)
        {
            _frame++;
            for (int i = _frame % 7; i < _crowd.Count; i += 97)
            {
                _blends[i].Request(0.3f);
                _crowd[i].Play(clips[(i + _frame / 7) % clips.Length], blendTime: 0);
            }
        }

        public override void AfterStep(float time, float dt)
        {
            float t = time / seconds;
            var position = new Vector3(Mathf.Lerp(-7f, 7f, t), Mathf.Lerp(3.2f, 7f, t), Mathf.Lerp(7f, 11f, t));
            view.transform.position = position;
            view.transform.rotation = Quaternion.LookRotation(new Vector3(0, 0.5f, -7f) - position);
        }
    }
}
