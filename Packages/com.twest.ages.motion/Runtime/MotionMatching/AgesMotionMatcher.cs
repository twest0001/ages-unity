// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Collections;
using UnityEngine;

namespace Ages.Motion
{
    /// <summary>
    /// A character animated by motion matching. Say where it should go with
    /// SetInput (velocity and facing), or hand it your own trajectory.
    /// </summary>
    [AddComponentMenu("AGES/Animation/Motion Matcher")]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesMotionMatcher.png")]
    public sealed unsafe class AgesMotionMatcher : AgesCharacter, IAgesClipPlayback
    {
        public List<AgesMotionDatabase> databases = new List<AgesMotionDatabase>();
        [Min(0)] public float blendTime = 0.2f;
        [Tooltip("Blend pose switches inertially instead of crossfading.")]
        public bool inertialBlend = true;
        [Min(0)] public float searchThrottle;
        [Min(0)] public float playRateMin = 1f;
        [Min(0)] public float playRateMax = 1f;
        public List<string> curveNames = new List<string>();
        public AgesRootMotionTarget rootMotion = AgesRootMotionTarget.Transform;
        [Range(0, 720), Tooltip("Degrees per second the character may be turned toward the wanted facing while " +
                                "moving, on top of what the clips turn. 0 = clips only. SetInput only.")]
        public float steering = 120f;

        [Header("Trajectory prediction")]
        [Min(0.01f), Tooltip("Seconds to cover half the way to the wanted velocity.")]
        public float velocityHalfLife = 0.2f;
        [Min(0.01f)] public float facingHalfLife = 0.1f;

        const int FutureSamples = 12;
        const float FutureStep = 0.1f, HistorySeconds = 1.2f;

        public AgesMmCharacter Instance { get; private set; }
        internal int StageIndex = -1;
        /// <summary>What played last frame: clip id, time, cost, flags.</summary>
        public AgesMmResult Result { get; private set; }
        public Vector3 DeltaPosition { get; private set; }
        public Quaternion DeltaRotation { get; private set; } = Quaternion.identity;
        /// <summary>The world-space samples of the last search, past to future.</summary>
        public IReadOnlyList<AgesTrajectorySample> Trajectory => _trajectory;
        public event Action<AgesAnimEvent> Event;

        readonly List<AgesTrajectorySample> _trajectory = new List<AgesTrajectorySample>();
        readonly List<AgesTrajectorySample> _history = new List<AgesTrajectorySample>(); // time = clock time
        readonly List<AgesTrajectorySample> _custom = new List<AgesTrajectorySample>();
        Vector3 _desiredVelocity, _velocity, _lastPosition;
        // With root motion: where a character controller following the input would be (history only).
        Vector3 _controllerPosition;
        Quaternion _desiredFacing = Quaternion.identity;
        float[] _curves = Array.Empty<float>();
        float _clock;
        uint _inputFlags;
        CharacterController _controller;

        public int CurveCount => _curves.Length;

        /// <summary>World-space velocity (m/s) and facing the character should move towards.</summary>
        public void SetInput(Vector3 desiredVelocity, Quaternion desiredFacing)
        {
            _desiredVelocity = desiredVelocity;
            _desiredFacing = desiredFacing;
            _custom.Clear();
        }

        /// <summary>Your own prediction instead of SetInput: world space, times relative to now.</summary>
        public void SetTrajectory(IEnumerable<AgesTrajectorySample> samples)
        {
            _custom.Clear();
            _custom.AddRange(samples);
        }

        /// <summary>Search again on the next frame even if throttled; interrupt drops the current clip's bias.</summary>
        public void ForceSearch(bool interrupt = false) =>
            _inputFlags |= AgesMotionH.AGES_MM_INPUT_FORCE_SEARCH | (interrupt ? AgesMotionH.AGES_MM_INPUT_INTERRUPT : 0u);

        /// <summary>After a teleport.</summary>
        public void ResetHistory()
        {
            _history.Clear();
            _velocity = Vector3.zero;
            _lastPosition = Root.position;
            _controllerPosition = Root.position;
            _inputFlags |= AgesMotionH.AGES_MM_INPUT_RESET;
        }

        /// <summary>The clip the search is playing.</summary>
        public bool TryGetDominantClip(out AgesClip clip, out float time, out float weight, out float rate)
        {
            clip = null;
            time = Result.time;
            weight = 1f;
            rate = Result.play_rate;
            foreach (var database in databases)
                if (database != null)
                    foreach (var entry in database.entries)
                        if (entry.clip != null && entry.clip.Id == Result.clip) clip = entry.clip;
            return clip != null;
        }

        public float GetCurve(string curveName)
        {
            int i = curveNames.IndexOf(curveName);
            return i >= 0 && i < _curves.Length ? _curves[i] : 0f;
        }

        protected override void OnJoined()
        {
            if (databases.Count == 0 || databases.Exists(d => d == null))
                throw new InvalidOperationException($"{name}: assign at least one motion database");
            var library = AgesMotionLibrary.Handle;
            AgesAssets.Register(library, skeleton);
            var ids = new ulong[databases.Count];
            for (int i = 0; i < ids.Length; i++)
            {
                AgesAssets.Register(library, databases[i]);
                ids[i] = databases[i].Id;
            }
            var names = new uint[curveNames.Count];
            for (int i = 0; i < names.Length; i++) names[i] = AgesCore.NameId(curveNames[i]);
            _curves = new float[names.Length];

            library.Complete();
            fixed (ulong* d = ids)
            fixed (uint* c = names)
            {
                var settings = new AgesMmCharacterSettings
                {
                    size = (uint)sizeof(AgesMmCharacterSettings),
                    version = AgesMotionDefsH.AGES_MM_CHARACTER_SETTINGS_VERSION,
                    blend_time = blendTime,
                    max_active_blends = 4,
                    ease = AgesAnimTypesH.AGES_EASE_LINEAR,
                    pose_reselect_history = 0.3f,
                    search_throttle_time = searchThrottle,
                    play_rate_min = playRateMin,
                    play_rate_max = playRateMax,
                    flags = inertialBlend ? AgesMotionDefsH.AGES_MM_CHAR_INERTIAL_BLEND : 0u,
                };
                var desc = new AgesMmCharacterDesc
                {
                    size = (uint)sizeof(AgesMmCharacterDesc),
                    version = AgesMotionH.AGES_MM_CHARACTER_DESC_VERSION,
                    skeleton = skeleton.Id,
                    databases = d,
                    database_count = (uint)ids.Length,
                    settings = &settings,
                    curve_count = (uint)names.Length,
                    curve_name_ids = names.Length > 0 ? c : null,
                    user_data = (ulong)GetEntityId().GetHashCode(),
                };
                AgesMmCharacter instance;
                AgesCore.Check(library.Api.mm_create(library.Context, &desc, &instance), "mm_create");
                Instance = instance;
            }
            _controller = GetComponent<CharacterController>();
            _desiredFacing = Root.rotation;
            ResetHistory();
            World.Stage<AgesMotionMatchingStage>().Add(this);
        }

        protected override void OnLeaving()
        {
            World.Stage<AgesMotionMatchingStage>().Remove(this);
            if (Instance.id == 0) return;
            var library = AgesMotionLibrary.Handle;
            library.Complete();
            library.Api.mm_destroy(library.Context, Instance);
            Instance = default;
        }

        /// <summary>Appends this frame's trajectory (past, now, predicted) and returns the input flags.</summary>
        internal uint BuildTrajectory(float dt, NativeList<AgesTrajectorySample> into)
        {
            var t = Root;
            _clock += dt;
            // With root motion the clips move the character, so its measured velocity cannot lead them:
            // a walking character would never look fast enough to pick a run. The search then sees a
            // velocity that follows the input, as a character controller's would. That goes for the past
            // samples too: the query's velocity "now" is taken from the newest history samples, so a
            // history of the character's own positions would hand the search the speed of the clip it is
            // already playing and lock the gait (a jog sped up to x1.15 never switches to a run). The
            // history is therefore the path of a simulated controller, placed so that it ends at the
            // character. UE's history is the capsule's, which its movement component moves the same way.
            bool simulated = rootMotion != AgesRootMotionTarget.None;
            if (_history.Count == 0) _controllerPosition = t.position;
            if (dt > 0)
            {
                _velocity = simulated
                    ? _desiredVelocity + (_velocity - _desiredVelocity) * Mathf.Pow(0.5f, dt / velocityHalfLife)
                    : (t.position - _lastPosition) / dt;
                _controllerPosition = simulated ? _controllerPosition + _velocity * dt : t.position;
            }
            _lastPosition = t.position;
            _history.Add(new AgesTrajectorySample { time = _clock, position = AgesPose.Vec(_controllerPosition), facing = AgesPose.Quat(t.rotation) });
            while (_history.Count > 2 && _history[1].time < _clock - HistorySeconds) _history.RemoveAt(0);

            _trajectory.Clear();
            if (_custom.Count > 0) _trajectory.AddRange(_custom);
            else
            {
                Vector3 anchor = (Vector3)t.position - _controllerPosition;
                foreach (var sample in _history)
                {
                    var past = sample;
                    past.time = sample.time - _clock;
                    past.position = AgesPose.Vec(new Vector3(sample.position.x, sample.position.y, sample.position.z) + anchor);
                    _trajectory.Add(past);
                }
                Predict(t);
            }
            foreach (var sample in _trajectory) into.Add(sample);
            uint flags = _inputFlags;
            _inputFlags = 0;
            return flags;
        }

        void Predict(Transform t)
        {
            var library = AgesMotionLibrary.Handle;
            var desc = new AgesTrajectoryPredictDesc
            {
                size = (uint)sizeof(AgesTrajectoryPredictDesc),
                version = AgesMotionH.AGES_TRAJECTORY_PREDICT_DESC_VERSION,
                position = AgesPose.Vec((Vector3)t.position),
                facing = AgesPose.Quat(t.rotation),
                velocity = AgesPose.Vec((Vector3)_velocity),
                velocity_half_life = velocityHalfLife,
                desired_velocity = AgesPose.Vec((Vector3)_desiredVelocity),
                facing_half_life = facingHalfLife,
                desired_facing = AgesPose.Quat(_desiredFacing),
                sample_count = FutureSamples,
                sample_dt = FutureStep,
            };
            var future = stackalloc AgesTrajectorySample[FutureSamples];
            AgesCore.Check(library.Api.trajectory_predict(library.Context, &desc, future), "trajectory_predict");
            for (int i = 0; i < FutureSamples; i++) _trajectory.Add(future[i]);
        }

        internal void ReadResults(in AgesMmResult result, in AgesTransform motion, NativeArray<float> curves, int curveOffset,
            NativeArray<AgesAnimEvent> events, int eventOffset, int eventCount)
        {
            Result = result;
            DeltaPosition = AgesPose.Position(motion);
            var q = new Quaternion(motion.rot.x, motion.rot.y, motion.rot.z, motion.rot.w);
            DeltaRotation = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w > 0.5f ? q : Quaternion.identity;
            for (int i = 0; i < _curves.Length; i++) _curves[i] = curves[curveOffset + i];
            Steer(World.LastDeltaTime);
            if (RootMotionModifiers.Count > 0)
            {
                var position = DeltaPosition;
                var rotation = DeltaRotation;
                ModifyRootMotion(World.LastDeltaTime, ref position, ref rotation);
                DeltaPosition = position;
                DeltaRotation = rotation;
            }
            ApplyRootMotion();
            var handler = Event;
            if (handler == null) return;
            for (int i = 0; i < eventCount; i++) handler(events[eventOffset + i]);
        }

        // The clips only turn in fixed amounts; this closes what is left.
        void Steer(float dt)
        {
            if (steering <= 0f || _custom.Count > 0 || _desiredVelocity.sqrMagnitude < 0.04f) return;
            var turned = Root.rotation * DeltaRotation;
            Vector3 forward = Vector3.ProjectOnPlane(turned * Vector3.forward, Vector3.up);
            Vector3 wanted = Vector3.ProjectOnPlane(_desiredFacing * Vector3.forward, Vector3.up);
            float turn = Mathf.Clamp(Vector3.SignedAngle(forward, wanted, Vector3.up), -steering * dt, steering * dt);
            DeltaRotation = Quaternion.Inverse(Root.rotation) * Quaternion.AngleAxis(turn, Vector3.up) * turned;
        }

        void ApplyRootMotion()
        {
            if (rootMotion == AgesRootMotionTarget.None) return;
            var t = Root;
            Vector3 world = t.TransformVector(DeltaPosition);
            Quaternion rotation = t.rotation * DeltaRotation;
            if (rootMotion == AgesRootMotionTarget.CharacterController && _controller != null && _controller.enabled)
            {
                _controller.Move(world);
                t.rotation = rotation;
            }
            else t.SetPositionAndRotation(t.position + world, rotation);
        }
    }
}
