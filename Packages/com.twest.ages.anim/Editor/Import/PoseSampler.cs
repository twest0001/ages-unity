// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Anim;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

namespace Ages.Anim.EditorTools
{
    /// <summary>
    /// A hidden copy of a skeleton's model playing one clip through a PlayableGraph,
    /// stepped by hand: Unity's own evaluation, for baking, previews and comparisons.
    /// </summary>
    public sealed class PoseSampler : IDisposable
    {
        public readonly GameObject Instance;
        /// <summary>The instance's transforms in skeleton order ([0] = the instance itself).</summary>
        public readonly Transform[] Bones;
        readonly Animator _animator;
        PlayableGraph _graph;
        AnimationClipPlayable _playable;
        float _time;

        public PoseSampler(AgesSkeleton skeleton, AnimationClip clip)
        {
            if (skeleton.source == null) throw new InvalidOperationException("the skeleton has no source model");
            Instance = UnityEngine.Object.Instantiate(skeleton.source);
            Instance.name = skeleton.source.name + " (AGES sampler)";
            Instance.hideFlags = HideFlags.HideAndDontSave;
            Instance.transform.SetPositionAndRotation(Vector3.zero, Quaternion.identity);
            Instance.SetActive(true);
            _animator = Instance.GetComponent<Animator>();
            if (_animator == null) _animator = Instance.AddComponent<Animator>();
            if (skeleton.avatar != null) _animator.avatar = skeleton.avatar;
            _animator.runtimeAnimatorController = null;
            _animator.applyRootMotion = true;
            _animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
            Bones = skeleton.Bind(Instance.transform);
            // Bones the clip does not animate keep the reference pose.
            for (int i = 1; i < Bones.Length; i++)
            {
                if (Bones[i] == null) continue;
                var r = skeleton.restPose[i];
                Bones[i].localPosition = r.position;
                Bones[i].localRotation = r.rotation;
                Bones[i].localScale = r.scale;
            }
            _graph = PlayableGraph.Create("AGES sampler");
            _graph.SetTimeUpdateMode(DirectorUpdateMode.Manual);
            var output = AnimationPlayableOutput.Create(_graph, "out", _animator);
            _playable = AnimationClipPlayable.Create(_graph, clip);
            _playable.SetApplyFootIK(false); // Animator states default to off
            _playable.SetApplyPlayableIK(false);
            output.SetSourcePlayable(_playable);
            _graph.Evaluate(0);
        }

        /// <summary>Moves forward to `time` and poses the bones; returns the root motion of the step.</summary>
        public void AdvanceTo(float time, out Vector3 deltaPosition, out Quaternion deltaRotation)
        {
            float dt = time - _time;
            _time = time;
            _graph.Evaluate(dt);
            deltaPosition = dt > 0 ? _animator.deltaPosition : Vector3.zero;
            deltaRotation = dt > 0 ? _animator.deltaRotation : Quaternion.identity;
        }

        /// <summary>Index of a root motion bone, or -1 when the name is empty.</summary>
        public static int MotionBone(AgesSkeleton skeleton, string name)
        {
            if (string.IsNullOrEmpty(name)) return -1;
            int i = skeleton.FindBone(name);
            if (i <= 0 || skeleton.parents[i] != 0)
                throw new InvalidOperationException($"root motion bone '{name}' must be a child of the root of {skeleton.name}");
            return i;
        }

        /// <summary>How far a child of the root has moved from its reference pose.</summary>
        public void BoneMotion(AgesSkeleton skeleton, int bone, out Vector3 position, out Quaternion rotation)
        {
            var rest = skeleton.restPose[bone];
            var space = Instance.transform;
            var t = Bones[bone];
            rotation = Quaternion.Inverse(space.rotation) * t.rotation * Quaternion.Inverse(rest.rotation);
            position = space.InverseTransformPoint(t.position) - rotation * rest.position;
        }

        public void Dispose()
        {
            if (_graph.IsValid()) _graph.Destroy();
            if (Instance != null) UnityEngine.Object.DestroyImmediate(Instance);
        }
    }
}
