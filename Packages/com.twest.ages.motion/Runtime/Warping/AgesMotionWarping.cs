// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Motion
{
    /// <summary>
    /// Bends root motion so a clip ends up where you want it: set a target under
    /// the name of the clip's warp window and the window's motion is skewed to hit
    /// it. Works on AGES Animator and Motion Matcher; on a Mecanim Animator list
    /// the AGES clips that match its states.
    /// </summary>
    [AddComponentMenu("AGES/Animation/Motion Warping")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesMotionWarping.png")]
    public sealed unsafe class AgesMotionWarping : MonoBehaviour, IAgesRootMotionModifier
    {
        [Tooltip("Mecanim only: AGES clips cooked from the AnimationClips the Animator plays.")]
        public List<AgesClip> mecanimClips = new List<AgesClip>();

        struct Target
        {
            public Transform follow;
            public Vector3 position;
            public Quaternion rotation;
            public bool track;
        }

        readonly Dictionary<string, Target> _targets = new Dictionary<string, Target>();
        AgesWarper _warper;
        AgesCharacter _character;
        Animator _animator;
        ulong _lastClip;
        float _lastTime;

        /// <summary>A world-space target for the warp windows with this name.</summary>
        public void SetTarget(string window, Vector3 position, Quaternion rotation) =>
            _targets[window] = new Target { position = position, rotation = rotation };

        /// <summary>A target taken from a Transform; follow = re-read it every frame, else when the window starts.</summary>
        public void SetTarget(string window, Transform at, bool follow = false) =>
            _targets[window] = new Target { follow = at, track = follow };

        public void ClearTarget(string window) => _targets.Remove(window);
        public void ClearTargets() => _targets.Clear();

        void OnEnable()
        {
            if (Application.isPlaying) Attach();
        }

        void Start()
        {
            if (Application.isPlaying) Attach();
        }

        void OnDisable() => Detach();

        /// <summary>Hooks into the character on this object. Tests and tools call this in edit mode.</summary>
        public void Attach()
        {
            _animator = GetComponent<Animator>();
            if (_character == null && TryGetComponent(out AgesCharacter character) && !character.PoseFromTransforms)
            {
                _character = character;
                _character.RootMotionModifiers.Add(this);
            }
            if (_warper.id != 0) return;
            var library = AgesMotionLibrary.Handle;
            var desc = new AgesWarperDesc { size = (uint)sizeof(AgesWarperDesc), version = AgesMotionH.AGES_WARPER_DESC_VERSION };
            AgesWarper warper;
            library.Complete();
            AgesCore.Check(library.Api.warper_create(library.Context, &desc, &warper), "warper_create");
            _warper = warper;
        }

        public void Detach()
        {
            if (_character != null) _character.RootMotionModifiers.Remove(this);
            _character = null;
            if (_warper.id == 0) return;
            var library = AgesMotionLibrary.Handle;
            library.Complete();
            library.Api.warper_destroy(library.Context, _warper);
            _warper = default;
        }

        public void ModifyRootMotion(AgesCharacter character, float deltaTime, ref Vector3 deltaPosition, ref Quaternion deltaRotation)
        {
            if (!(character is IAgesClipPlayback playback) || !playback.TryGetDominantClip(out var clip, out float time, out float weight, out float rate))
                return;
            Warp(character.Root, clip, time, weight, rate, deltaTime, ref deltaPosition, ref deltaRotation);
        }

        // With this method on the object, Mecanim root motion is applied here, warped.
        void OnAnimatorMove()
        {
            if (_animator == null) return;
            var t = _animator.transform;
            var rotationBefore = t.rotation;
            Vector3 delta = t.InverseTransformVector(_animator.deltaPosition);
            Quaternion turn = _animator.deltaRotation;
            if (_character == null && TryGetMecanimClip(out var clip, out float time))
                Warp(t, clip, time, 1f, _animator.speed, Time.deltaTime, ref delta, ref turn);
            t.SetPositionAndRotation(t.position + t.TransformVector(delta), turn * rotationBefore);
        }

        bool TryGetMecanimClip(out AgesClip clip, out float time)
        {
            clip = null;
            time = 0f;
            var playing = _animator.GetCurrentAnimatorClipInfo(0);
            if (playing.Length == 0) return false;
            foreach (var candidate in mecanimClips)
                if (candidate != null && candidate.source == playing[0].clip) clip = candidate;
            if (clip == null) return false;
            var state = _animator.GetCurrentAnimatorStateInfo(0);
            float normalized = state.loop ? Mathf.Repeat(state.normalizedTime, 1f) : Mathf.Clamp01(state.normalizedTime);
            time = normalized * clip.Duration;
            return true;
        }

        void Warp(Transform root, AgesClip clip, float time, float weight, float rate, float deltaTime,
            ref Vector3 deltaPosition, ref Quaternion deltaRotation)
        {
            if (_warper.id == 0 || deltaTime <= 0f) return;
            var library = AgesMotionLibrary.Handle;
            AgesAssets.Register(library, clip);
            // A restarted one-shot starts a new interval; a looping clip's wrap is the library's to handle.
            bool continuing = clip.Id == _lastClip && (clip.Looping || time >= _lastTime);
            float previous = continuing ? _lastTime : Mathf.Max(0f, time - deltaTime * rate);
            _lastClip = clip.Id;
            _lastTime = time;

            var targets = stackalloc AgesWarpTarget[16];
            int count = 0;
            foreach (var pair in _targets)
            {
                if (count == 16) break;
                var target = pair.Value;
                Vector3 position = target.follow != null ? target.follow.position : target.position;
                Quaternion rotation = target.follow != null ? target.follow.rotation : target.rotation;
                targets[count++] = new AgesWarpTarget
                {
                    name_id = AgesCore.NameId(pair.Key),
                    flags = target.track ? AgesMotionH.AGES_WARP_TARGET_FOLLOW : 0u,
                    world = AgesPose.Make(position, rotation, Vector3.one),
                };
            }

            var input = new AgesWarpInput
            {
                world_from_model = AgesPose.Make(root.position, root.rotation, root.lossyScale),
                root_motion = AgesPose.Make(deltaPosition, deltaRotation, Vector3.one),
                clip = clip.Id,
                prev_time = previous,
                time = time,
                weight = weight,
                play_rate = rate,
                targets = targets,
                target_count = (uint)count,
            };
            AgesTransform warped;
            var warper = _warper;
            var frame = new AgesWarpFrame
            {
                size = (uint)sizeof(AgesWarpFrame),
                version = AgesMotionH.AGES_WARP_FRAME_VERSION,
                dt = deltaTime,
                instances = &warper,
                instance_count = 1,
                inputs = &input,
                root_motion_out = &warped,
            };
            library.Api.warp_range(library.Context, &frame, 0, 1, 0);
            deltaPosition = AgesPose.Position(warped);
            deltaRotation = AgesPose.Rotation(warped);
        }
    }
}
