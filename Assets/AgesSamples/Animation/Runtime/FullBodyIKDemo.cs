// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Ages.Retarget;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>Hands and feet chase four moving markers with the full body solver.</summary>
    public sealed class FullBodyIKDemo : SampleDirector
    {
        public AgesAnimator character;
        public AgesIK ik;
        public AgesClip idle;
        public string[] goals;
        public Transform[] markers;
        public Vector3[] centres;
        public Vector3[] reach;

        Quaternion[] _rotations;

        protected override void OnBegin()
        {
            character.Join(World);
            character.Play(idle, blendTime: 0);
            _rotations = new Quaternion[goals.Length];
            for (int i = 0; i < goals.Length; i++)
            {
                var goal = ik.rig.goals[ik.rig.FindGoal(goals[i])];
                int bone = character.skeleton.FindBone(goal.bone);
                _rotations[i] = character.Bones[bone].rotation;
            }
            ik.Attach(World);
        }

        public override void Tick(float time, float dt)
        {
            for (int i = 0; i < goals.Length; i++)
            {
                float t = time * (1.1f + 0.17f * i) + i * 1.7f;
                var offset = Vector3.Scale(reach[i], new Vector3(Mathf.Sin(t), Mathf.Sin(t * 0.7f), Mathf.Cos(t * 0.9f)));
                markers[i].position = centres[i] + offset;
                ik.SetGoal(goals[i], markers[i].position, _rotations[i]);
            }
        }
    }
}
