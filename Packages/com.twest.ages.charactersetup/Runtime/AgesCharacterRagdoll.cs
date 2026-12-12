// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.CharacterSetup
{
    /// <summary>What a character's body is doing.</summary>
    public enum RagdollState
    {
        /// <summary>The animation drives the bones; bone bodies follow it.</summary>
        Animated,
        /// <summary>Physics drives the bones; the animation still shows through in proportion to the muscle strength.</summary>
        Active,
        /// <summary>Full ragdoll: physics drives every bone.</summary>
        Ragdoll,
        /// <summary>Blending from the ragdoll pose back to the animation.</summary>
        GettingUp,
    }

    /// <summary>
    /// A humanoid that moves between animation and ragdoll. <see cref="Fall"/> drops it into a full ragdoll,
    /// <see cref="Stumble"/> weakens the muscles of an active ragdoll for a readable wobble and recovery,
    /// <see cref="GetUp"/> stands it back up (turned to match how it lies) with a blend into a get-up animation,
    /// and <see cref="Push"/> turns an impact into whichever of these it deserves. The bones come from
    /// <see cref="HumanoidSetup"/> (or the Character Setup window).
    /// </summary>
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(10000)]
    [AddComponentMenu("AGES/Character Setup/Character Ragdoll")]
    [Icon("Packages/com.twest.ages.charactersetup/Editor/Icons/AgesCharactersetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.charactersetup/Documentation~/index.md")]
    public sealed class AgesCharacterRagdoll : MonoBehaviour
    {
        static readonly List<AgesCharacterRagdoll> s_Live = new List<AgesCharacterRagdoll>();
        /// <summary>Every enabled character ragdoll.</summary>
        public static IReadOnlyList<AgesCharacterRagdoll> Live => s_Live;

        [Header("Body")]
        [Tooltip("The character's Animator. Empty: found on this object or below.")] public Animator animator;
        [Tooltip("The simulated bones, parents first. Filled by Set Up; the first one is the hips.")] public List<RagdollBodyRef> bodies = new List<RagdollBodyRef>();
        [Tooltip("Turned off while the character is a ragdoll (the character controller or capsule that moves it around).")] public List<Behaviour> disableBehaviours = new List<Behaviour>();
        [Tooltip("Colliders turned off while the character is a ragdoll.")] public List<Collider> disableColliders = new List<Collider>();

        [Header("Falling")]
        [Tooltip("An impact at or above this (N·s) knocks the character into a full ragdoll.")] [Min(0)] public float knockdownImpulse = 160f;
        [Tooltip("An impact at or above this (N·s) makes the character stumble.")] [Min(0)] public float stumbleImpulse = 45f;
        [Tooltip("Fall by itself when the hips drop below this share of the standing height, or tilt past the angle below.")] [Range(0.1f, 1f)] public float fallHeightRatio = 0.55f;
        [Tooltip("Hips tilt (degrees from upright) past which a stumble ends in a fall.")] [Range(20f, 120f)] public float fallTilt = 65f;

        [Header("Active ragdoll")]
        [Tooltip("Joint muscle strength at full: how hard the bones are pulled to the animated pose (N·m/rad).")] [Min(0)] public float muscleStrength = 900f;
        [Tooltip("Joint muscle damping at full.")] [Min(0)] public float muscleDamping = 60f;
        [Tooltip("Muscle strength share over the stumble: x is the time share (0-1), y the strength (0-1). Weak first, then back to full.")]
        public AnimationCurve stumbleCurve = new AnimationCurve(new Keyframe(0f, 0.2f), new Keyframe(0.3f, 0.3f), new Keyframe(1f, 1f));
        [Tooltip("How long a stumble lasts, in seconds.")] [Min(0.1f)] public float stumbleTime = 1.6f;
        [Tooltip("How firmly the hips are held over the animated position while stumbling (N per m, per kg).")] [Min(0)] public float balance = 60f;

        [Header("Getting up")]
        [Tooltip("Stand up by itself once the ragdoll has come to rest.")] public bool autoGetUp = true;
        [Tooltip("The ragdoll counts as at rest below this speed (m/s).")] [Min(0)] public float restSpeed = 0.4f;
        [Tooltip("Seconds at rest before getting up.")] [Min(0)] public float restTime = 1.2f;
        [Tooltip("Never get up before this many seconds after falling.")] [Min(0)] public float minRagdollTime = 1.0f;
        [Tooltip("Get up after this many seconds even when still moving.")] [Min(1)] public float maxRagdollTime = 12f;
        [Tooltip("Seconds to blend from the ragdoll pose to the animation.")] [Min(0.05f)] public float getUpBlendTime = 0.9f;
        [Tooltip("Animator state played when getting up from the back (face up). Empty: none.")] public string getUpFromBackState = "GetUpBack";
        [Tooltip("Animator state played when getting up from the front (face down). Empty: none.")] public string getUpFromFrontState = "GetUpFront";
        [Tooltip("Layers that count as ground when standing back up.")] public LayerMask groundMask = ~0;

        [Header("Events")]
        public UnityEvent onFall = new UnityEvent();
        public UnityEvent onStumble = new UnityEvent();
        [Tooltip("Raised when the character starts to get up; the argument is true when it lay face up.")] public UnityEvent<bool> onGetUp = new UnityEvent<bool>();
        public UnityEvent onStanding = new UnityEvent();

        // runtime
        RagdollState _state = RagdollState.Animated;
        bool _initialized;
        float _stateTime, _restTimer, _muscle = 1f, _standHeight = 1f, _blendTime;
        Vector3 _rootVelocity, _lastRootPosition, _animHipsPosition;
        Quaternion _animHipsRotation = Quaternion.identity;
        Vector3 _frontInHips;
        Quaternion[] _snapshot;
        Vector3 _snapshotHipsPosition;
        bool _blendFromActive;
        readonly List<Rigidbody> _bodyList = new List<Rigidbody>();
        // Bones above the hips that are not simulated (a "Body" or "Root" bone that the legs and hips hang from).
        // They are skinned too, so they follow the hips while the character is simulated.
        readonly List<Transform> _ancestors = new List<Transform>();
        readonly List<Vector3> _ancestorRestPosition = new List<Vector3>();
        readonly List<Quaternion> _ancestorRestRotation = new List<Quaternion>();
        float _appliedStrength = -1f;

        public RagdollState State => _state;
        public bool IsStanding => _state == RagdollState.Animated;
        /// <summary>True while physics drives any of the bones.</summary>
        public bool IsSimulated => _state != RagdollState.Animated && _state != RagdollState.GettingUp;
        public Rigidbody Hips => bodies.Count > 0 ? bodies[0].body : null;
        public float StandingHeight => _standHeight;
        /// <summary>Current muscle strength share (1 = full animation hold).</summary>
        public float Muscle => _muscle;
        /// <summary>Raised on every state change with the new state.</summary>
        public event Action<RagdollState> StateChanged;

        void Reset() => animator = GetComponentInChildren<Animator>();

        void OnEnable()
        {
            s_Live.Add(this);
            Initialize();
        }

        void OnDisable() => s_Live.Remove(this);

        /// <summary>Registers the ragdoll as enabled does; for tests that run without Play mode.</summary>
        public void OnEnableForTest() { if (!s_Live.Contains(this)) s_Live.Add(this); }

        /// <summary>Prepares the bodies (collision pairs, rest data). Runs by itself; tests and tools may call it.</summary>
        public void Initialize()
        {
            if (_initialized || bodies.Count == 0) return;
            if (animator == null) animator = GetComponentInChildren<Animator>();
            _bodyList.Clear();
            foreach (var b in bodies) if (b != null && b.body != null) _bodyList.Add(b.body);
            if (_bodyList.Count == 0) return;
            _initialized = true;

            var hips = bodies[0].bone;
            _ancestors.Clear(); _ancestorRestPosition.Clear(); _ancestorRestRotation.Clear();
            for (var p = hips.parent; p != null && p != transform; p = p.parent)
            {
                _ancestors.Insert(0, p);
                _ancestorRestPosition.Insert(0, p.localPosition);
                _ancestorRestRotation.Insert(0, p.localRotation);
            }
            _standHeight = Mathf.Max(0.2f, Vector3.Dot(hips.position - transform.position, transform.up));
            _frontInHips = Quaternion.Inverse(hips.rotation) * transform.forward;
            _lastRootPosition = transform.position;

            // Bones never collide with the character's own controller or with each other where they overlap.
            foreach (var c in GetComponentsInParent<Collider>(true))
                if (c != null && !IsBone(c)) IgnoreAll(c);
            foreach (var c in GetComponents<Collider>()) IgnoreAll(c);
            foreach (var c in GetComponentsInChildren<CharacterController>(true)) IgnoreAll(c);
            for (int i = 0; i < bodies.Count; i++)
            {
                var a = bodies[i].collider;
                if (a == null) continue;
                for (int j = i + 1; j < bodies.Count; j++)
                {
                    var b = bodies[j].collider;
                    if (b == null) continue;
                    bool related = bodies[j].joint != null && bodies[j].joint.connectedBody == bodies[i].body ||
                                   bodies[i].joint != null && bodies[i].joint.connectedBody == bodies[j].body;
                    if (related || a.bounds.Intersects(b.bounds)) Physics.IgnoreCollision(a, b);
                }
                if (a.GetComponent<RagdollBoneRelay>() == null) a.gameObject.AddComponent<RagdollBoneRelay>().owner = this;
                else a.GetComponent<RagdollBoneRelay>().owner = this;
            }
            if (_state == RagdollState.Animated) SetBodiesKinematic(true);
        }

        bool IsBone(Collider c)
        {
            foreach (var b in bodies) if (b != null && b.collider == c) return true;
            return false;
        }

        void IgnoreAll(Collider other)
        {
            foreach (var b in bodies) if (b != null && b.collider != null && b.collider != other) Physics.IgnoreCollision(b.collider, other);
        }

        // ---- API -------------------------------------------------------------------------------------------------

        /// <summary>Full ragdoll now. The character keeps the speed it had and takes <paramref name="impulse"/> (N·s) at <paramref name="point"/>.</summary>
        public void Fall(Vector3 impulse = default, Vector3? point = null)
        {
            Initialize();
            if (!_initialized) return;
            if (_state == RagdollState.Ragdoll) { Push(impulse, point ?? Hips.worldCenterOfMass); return; }
            bool wasActive = _state == RagdollState.Active;
            if (!wasActive) Physics.SyncTransforms();
            SetBodiesKinematic(false);
            if (animator != null) animator.enabled = false;
            foreach (var b in disableBehaviours) if (b != null) b.enabled = false;
            foreach (var c in disableColliders) if (c != null) c.enabled = false;
            SetMuscle(0f);
            if (!wasActive) foreach (var rb in _bodyList) { rb.linearVelocity = _rootVelocity; rb.angularVelocity = Vector3.zero; }
            Enter(RagdollState.Ragdoll);
            _restTimer = 0f;
            if (impulse != Vector3.zero) Push(impulse, point ?? Hips.worldCenterOfMass);
            onFall.Invoke();
        }

        /// <summary>
        /// An active ragdoll for <see cref="stumbleTime"/> seconds: the muscles weaken, the body wobbles toward the
        /// animated pose, then recovers. A hard enough stumble ends in a fall.
        /// </summary>
        public void Stumble(Vector3 impulse = default, Vector3? point = null)
        {
            Initialize();
            if (!_initialized) return;
            if (_state == RagdollState.Ragdoll || _state == RagdollState.GettingUp) return;
            if (_state == RagdollState.Animated)
            {
                Physics.SyncTransforms();
                SetBodiesKinematic(false);
                foreach (var rb in _bodyList) { rb.linearVelocity = _rootVelocity; rb.angularVelocity = Vector3.zero; }
                Enter(RagdollState.Active);
                onStumble.Invoke();
            }
            _stateTime = 0f; // a second shove restarts the wobble
            SetMuscle(stumbleCurve.Evaluate(0f));
            if (impulse != Vector3.zero) Push(impulse, point ?? Hips.worldCenterOfMass);
        }

        /// <summary>Stands the character up: turned to match how it lies, blending into the get-up animation.</summary>
        public void GetUp()
        {
            if (_state != RagdollState.Ragdoll && _state != RagdollState.Active) return;
            bool fromActive = _state == RagdollState.Active;
            var hips = bodies[0].bone;
            bool faceUp = true;
            Vector3 forward = transform.forward;
            if (!fromActive)
            {
                Vector3 front = hips.rotation * _frontInHips;
                faceUp = Vector3.Dot(front, Vector3.up) > 0f;
                // Head direction along the ground: stand facing away from the head when lying face up, toward it face down.
                Transform head = null;
                foreach (var b in bodies) if (b.role == HumanBodyBones.Head) head = b.bone;
                Vector3 along = head != null ? head.position - hips.position : -front;
                along = Vector3.ProjectOnPlane(along, Vector3.up);
                if (along.sqrMagnitude < 0.01f) along = Vector3.ProjectOnPlane(faceUp ? -front : front, Vector3.up);
                if (along.sqrMagnitude < 0.01f) along = transform.forward;
                forward = (faceUp ? -along : along).normalized;
                if (forward.sqrMagnitude < 0.01f) forward = transform.forward;
            }

            // Remember each bone's world pose, move the character to the body, and put the bones back where they were.
            var worldPos = new Vector3[bodies.Count];
            var worldRot = new Quaternion[bodies.Count];
            for (int i = 0; i < bodies.Count; i++) { worldPos[i] = bodies[i].bone.position; worldRot[i] = bodies[i].bone.rotation; }
            if (!fromActive)
            {
                Vector3 at = hips.position;
                var origin = at + Vector3.up * 0.6f;
                if (Physics.Raycast(origin, Vector3.down, out var hit, 4f, groundMask, QueryTriggerInteraction.Ignore) && !IsOwnCollider(hit.collider))
                    at.y = hit.point.y;
                else at.y = transform.position.y;
                transform.SetPositionAndRotation(at, Quaternion.LookRotation(forward, Vector3.up));
                for (int i = 0; i < bodies.Count; i++) bodies[i].bone.SetPositionAndRotation(worldPos[i], worldRot[i]);
            }
            RestoreAncestors(); // the animation takes over from the rest frame, with the bones where they were
            for (int i = 0; i < bodies.Count; i++) bodies[i].bone.SetPositionAndRotation(worldPos[i], worldRot[i]);
            _snapshot = new Quaternion[bodies.Count];
            for (int i = 0; i < bodies.Count; i++) _snapshot[i] = bodies[i].bone.localRotation;
            _snapshotHipsPosition = hips.localPosition;
            _blendFromActive = fromActive;

            SetBodiesKinematic(true);
            foreach (var b in disableBehaviours) if (b != null) b.enabled = true;
            foreach (var c in disableColliders) if (c != null) c.enabled = true;
            SetMuscle(1f);
            if (animator != null)
            {
                animator.enabled = true;
                string state = faceUp ? getUpFromBackState : getUpFromFrontState;
                if (!fromActive && !string.IsNullOrEmpty(state))
                {
                    int hash = Animator.StringToHash(state);
                    if (animator.HasState(0, hash)) animator.CrossFadeInFixedTime(hash, 0.05f, 0);
                }
            }
            _blendTime = 0f;
            Enter(RagdollState.GettingUp);
            if (!fromActive) onGetUp.Invoke(faceUp);
        }

        bool IsOwnCollider(Collider c) => c != null && c.transform.IsChildOf(transform);

        /// <summary>
        /// An impact at a point: while standing it stumbles or knocks the character down, depending on the size;
        /// while simulated it pushes the nearest bone. <paramref name="impulse"/> is in N·s.
        /// </summary>
        public void Push(Vector3 impulse, Vector3 point)
        {
            Initialize();
            if (!_initialized || impulse == Vector3.zero) return;
            float size = impulse.magnitude;
            if (_state == RagdollState.Animated || _state == RagdollState.GettingUp)
            {
                if (_state == RagdollState.GettingUp) return;
                if (size >= knockdownImpulse) Fall(impulse, point);
                else if (size >= stumbleImpulse) Stumble(impulse, point);
                return;
            }
            var rb = Nearest(point);
            if (rb != null) rb.AddForceAtPosition(impulse, point, ForceMode.Impulse);
            if (_state == RagdollState.Active && size >= knockdownImpulse) Fall();
        }

        /// <summary>Pushes every character ragdoll within <paramref name="radius"/> away from a point.</summary>
        public static void Explode(Vector3 centre, float impulse, float radius)
        {
            for (int i = s_Live.Count - 1; i >= 0; i--)
            {
                var r = s_Live[i];
                if (r == null || r.Hips == null) continue;
                Vector3 to = r.Hips.worldCenterOfMass - centre;
                float d = to.magnitude;
                if (d > radius) continue;
                float falloff = 1f - d / Mathf.Max(radius, 1e-3f);
                Vector3 dir = d > 1e-3f ? to / d : Vector3.up;
                dir = (dir + Vector3.up * 0.4f).normalized;
                r.Push(dir * impulse * falloff, r.Hips.worldCenterOfMass);
            }
        }

        Rigidbody Nearest(Vector3 point)
        {
            Rigidbody best = null;
            float bestD = float.MaxValue;
            foreach (var rb in _bodyList)
            {
                float d = (rb.worldCenterOfMass - point).sqrMagnitude;
                if (d < bestD) { bestD = d; best = rb; }
            }
            return best;
        }

        /// <summary>Sets the muscle strength share (0 = limp, 1 = holds the animated pose) of the joints.</summary>
        public void SetMuscle(float share)
        {
            _muscle = Mathf.Clamp01(share);
            if (Mathf.Abs(_appliedStrength - _muscle) < 0.002f) return;
            _appliedStrength = _muscle;
            float spring = muscleStrength * _muscle;
            float damper = muscleDamping * _muscle + 2f; // a limp limb keeps a little damping so it does not whip
            foreach (var b in bodies)
            {
                if (b == null || b.joint == null) continue;
                b.joint.slerpDrive = new JointDrive { positionSpring = spring, positionDamper = damper, maximumForce = float.MaxValue };
            }
        }

        /// <summary>The ragdoll's speed (largest body speed), m/s.</summary>
        public float Speed
        {
            get
            {
                float s = 0f;
                foreach (var rb in _bodyList) s = Mathf.Max(s, rb.linearVelocity.magnitude);
                return s;
            }
        }

        // ---- the loop --------------------------------------------------------------------------------------------

        void FixedUpdate() => FixedStep();

        /// <summary>Holds the hips of an active ragdoll over the animated position. Runs from FixedUpdate; tests call it directly.</summary>
        public void FixedStep()
        {
            if (!_initialized) return;
            if (_state == RagdollState.Active)
            {
                // Hold the hips over the animated position so the character wobbles instead of collapsing.
                var rb = Hips;
                Vector3 error = _animHipsPosition - rb.position;
                // Weak muscles still keep most of the hip support, or a stumble would just be a collapse.
                float support = Mathf.Lerp(_muscle, 1f, 0.6f);
                float total = 0f;
                foreach (var body in _bodyList) total += body.mass;
                // A spring on the whole body's weight with damping near critical for the hips' own mass.
                float k = balance * total * support;
                Vector3 force = error * k - rb.linearVelocity * (2f * Mathf.Sqrt(k * rb.mass) * 0.5f);
                force.y = Mathf.Max(force.y, 0f) * 1f;
                rb.AddForce(force, ForceMode.Force);
                // Keep the hips upright over the animated orientation: without this the body just tips over.
                (_animHipsRotation * Quaternion.Inverse(rb.rotation)).ToAngleAxis(out float angle, out Vector3 axis);
                if (angle > 180f) angle -= 360f;
                if (axis.sqrMagnitude > 0.5f)
                {
                    const float w = 25f; // natural frequency of the upright spring, rad/s
                    rb.AddTorque(axis * (angle * Mathf.Deg2Rad * w * w * support) - rb.angularVelocity * (2f * w * support), ForceMode.Acceleration);
                }
            }
        }

        void LateUpdate() => Step(Time.deltaTime);

        /// <summary>Advances the state machine by <paramref name="dt"/> seconds. Runs from LateUpdate; tests call it directly.</summary>
        public void Step(float dt)
        {
            if (!_initialized) { Initialize(); if (!_initialized) return; }
            if (dt > 0f) _rootVelocity = (transform.position - _lastRootPosition) / dt;
            _lastRootPosition = transform.position;
            _stateTime += dt;
            switch (_state)
            {
                case RagdollState.Active: StepActive(dt); break;
                case RagdollState.Ragdoll: StepRagdoll(dt); break;
                case RagdollState.GettingUp: StepBlend(dt); break;
            }
        }

        void StepActive(float dt)
        {
            // The animator wrote the target pose into the bones: turn it into joint targets, then put the simulated pose back.
            var hips = bodies[0].bone;
            _animHipsPosition = hips.position;
            _animHipsRotation = hips.rotation;
            for (int i = 1; i < bodies.Count; i++)
            {
                var b = bodies[i];
                if (b.joint == null) continue;
                SetTargetRotationLocal(b.joint, b.bone.localRotation, b.restLocalRotation);
            }
            for (int i = 0; i < bodies.Count; i++) bodies[i].bone.SetPositionAndRotation(bodies[i].body.position, bodies[i].body.rotation);
            FollowAncestors();

            float t = Mathf.Clamp01(_stateTime / Mathf.Max(0.1f, stumbleTime));
            SetMuscle(stumbleCurve.Evaluate(t));

            float tilt = Vector3.Angle(bodies[0].bone.up, Vector3.up);
            float height = Vector3.Dot(bodies[0].body.position - transform.position, Vector3.up);
            if (t > 0.15f && (height < _standHeight * fallHeightRatio || tilt > fallTilt && _muscle < 0.9f))
            {
                Fall();
                return;
            }
            if (t >= 1f && tilt < 25f && height > _standHeight * 0.8f) GetUp();
        }

        /// <summary>
        /// Moves the unsimulated bones above the hips with the hips, so skin weighted to them does not stay behind.
        /// Moving a parent moves its other children too (the legs under a "Body" bone), so every body is put back after.
        /// </summary>
        void FollowAncestors()
        {
            if (_ancestors.Count == 0) return;
            var hips = bodies[0].bone;
            var poses = new (Vector3, Quaternion)[bodies.Count];
            for (int i = 0; i < bodies.Count; i++) poses[i] = (bodies[i].bone.position, bodies[i].bone.rotation);
            // Each bone's local pose under its parent is its rest pose (the hips' is the remembered one), so the chain is walked
            // up from the hips with those rather than with locals that change as parents move.
            Matrix4x4 child = Matrix4x4.TRS(hips.position, hips.rotation, hips.lossyScale);
            Vector3 localPosition = bodies[0].restLocalPosition;
            Quaternion localRotation = bodies[0].restLocalRotation;
            Vector3 localScale = hips.localScale;
            for (int i = _ancestors.Count - 1; i >= 0; i--)
            {
                var p = _ancestors[i];
                child *= Matrix4x4.TRS(localPosition, localRotation, localScale).inverse;
                p.SetPositionAndRotation(child.GetColumn(3), child.rotation);
                localPosition = _ancestorRestPosition[i];
                localRotation = _ancestorRestRotation[i];
                localScale = p.localScale;
            }
            for (int i = 0; i < bodies.Count; i++) bodies[i].bone.SetPositionAndRotation(poses[i].Item1, poses[i].Item2);
        }

        void RestoreAncestors()
        {
            for (int i = 0; i < _ancestors.Count; i++) _ancestors[i].SetLocalPositionAndRotation(_ancestorRestPosition[i], _ancestorRestRotation[i]);
        }

        void StepRagdoll(float dt)
        {
            FollowAncestors();
            if (!autoGetUp) return;
            if (_stateTime >= maxRagdollTime) { GetUp(); return; }
            if (_stateTime < minRagdollTime) return;
            if (Speed < restSpeed) _restTimer += dt; else _restTimer = 0f;
            if (_restTimer >= restTime) GetUp();
        }

        void StepBlend(float dt)
        {
            _blendTime += dt;
            float time = _blendFromActive ? Mathf.Min(0.35f, getUpBlendTime) : getUpBlendTime;
            float w = Mathf.SmoothStep(0f, 1f, Mathf.Clamp01(_blendTime / Mathf.Max(0.05f, time)));
            for (int i = 0; i < bodies.Count; i++)
                bodies[i].bone.localRotation = Quaternion.Slerp(_snapshot[i], bodies[i].bone.localRotation, w);
            bodies[0].bone.localPosition = Vector3.Lerp(_snapshotHipsPosition, bodies[0].bone.localPosition, w);
            if (w >= 1f) Enter(RagdollState.Animated);
        }

        void Enter(RagdollState state)
        {
            if (_state == state) return;
            _state = state;
            _stateTime = 0f;
            if (state == RagdollState.Animated)
            {
                SetBodiesKinematic(true);
                _lastRootPosition = transform.position;
                onStanding.Invoke();
            }
            StateChanged?.Invoke(state);
        }

        void SetBodiesKinematic(bool kinematic)
        {
            foreach (var rb in _bodyList)
            {
                if (rb == null) continue;
                if (!kinematic) { rb.isKinematic = false; rb.WakeUp(); }
                else
                {
                    if (!rb.isKinematic) { rb.linearVelocity = Vector3.zero; rb.angularVelocity = Vector3.zero; }
                    rb.isKinematic = true;
                }
            }
        }

        // ---- joint targets ---------------------------------------------------------------------------------------

        /// <summary>Sets a ConfigurableJoint's slerp target so the bone reaches <paramref name="targetLocal"/> (its start rotation is <paramref name="startLocal"/>).</summary>
        public static void SetTargetRotationLocal(ConfigurableJoint joint, Quaternion targetLocal, Quaternion startLocal)
        {
            Vector3 right = joint.axis;
            Vector3 forward = Vector3.Cross(joint.axis, joint.secondaryAxis).normalized;
            Vector3 up = Vector3.Cross(forward, right).normalized;
            var toJoint = Quaternion.LookRotation(forward, up);
            var result = Quaternion.Inverse(toJoint);
            result *= Quaternion.Inverse(targetLocal) * startLocal;
            result *= toJoint;
            joint.targetRotation = result;
        }

        // ---- impacts ---------------------------------------------------------------------------------------------

        internal void OnBoneCollision(Collision collision)
        {
            if (_state == RagdollState.GettingUp) return;
            var other = collision.rigidbody;
            // Hits from the character's own bones do not count.
            if (other != null && IsBodyOf(other)) return;
            if (collision.collider != null && collision.collider.transform.IsChildOf(transform)) return;
            float size = collision.impulse.magnitude;
            Vector3 normal = collision.contactCount > 0 ? collision.GetContact(0).normal : collision.impulse.normalized;
            Vector3 impulse = normal * size; // contact normals point away from the other body
            if (_state == RagdollState.Animated)
            {
                // Static scenery does not knock a standing character over.
                if (other == null || other.isKinematic && size < 1e-3f) return;
                if (size < stumbleImpulse) return;
                Push(impulse, collision.contactCount > 0 ? collision.GetContact(0).point : transform.position);
            }
            else if (_state == RagdollState.Active && size >= knockdownImpulse) Fall();
        }

        bool IsBodyOf(Rigidbody rb) => _bodyList.Contains(rb);

        void OnDrawGizmosSelected()
        {
            Gizmos.color = _state == RagdollState.Animated ? new Color(0.3f, 0.9f, 0.4f) : new Color(1f, 0.6f, 0.2f);
            foreach (var b in bodies)
            {
                if (b == null || b.bone == null) continue;
                if (b.joint != null && b.joint.connectedBody != null) Gizmos.DrawLine(b.bone.position, b.joint.connectedBody.position);
                Gizmos.DrawWireSphere(b.bone.position, 0.025f);
            }
        }
    }

    /// <summary>Forwards bone collisions to the character ragdoll.</summary>
    [AddComponentMenu("")]
    internal sealed class RagdollBoneRelay : MonoBehaviour
    {
        public AgesCharacterRagdoll owner;
        void OnCollisionEnter(Collision collision) { if (owner != null) owner.OnBoneCollision(collision); }
    }
}
