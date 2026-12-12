// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;
#if AGES_INPUT_SYSTEM
using UnityEngine.InputSystem;
#endif

namespace Ages.Move
{
    /// <summary>Who simulates a character in a networked world.</summary>
    public enum AgesMoveRole
    {
        /// <summary>Not networked.</summary>
        Standalone = AgesMoveH.AGES_MOVE_ROLE_STANDALONE,
        /// <summary>The server's copy: its state is the truth.</summary>
        Authority = AgesMoveH.AGES_MOVE_ROLE_AUTHORITY,
        /// <summary>The owning client's copy: predicted, then reconciled.</summary>
        Autonomous = AgesMoveH.AGES_MOVE_ROLE_AUTONOMOUS,
        /// <summary>Everyone else's copy: interpolated from server states.</summary>
        Simulated = AgesMoveH.AGES_MOVE_ROLE_SIMULATED,
    }

    /// <summary>
    /// A character driven by the movement library. Give it input (Move, Look, Jump,
    /// Crouch) from your own code or AI, and push it around with Launch, Dash,
    /// Teleport and layered move assets. The transform follows the simulation; the
    /// optional visual child is smoothed between ticks.
    /// </summary>
    [AddComponentMenu("AGES/Movement/Character Motor")]
    [RequireComponent(typeof(CapsuleCollider))]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/Motor.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    public sealed unsafe class AgesCharacterMotor : MonoBehaviour
    {
        [Tooltip("Modes and their settings. Required.")]
        public AgesMovementSet movementSet;
        [Tooltip("Empty: the first motion world in the scene, or one made for you.")]
        public AgesMotionWorld world;
        [Tooltip("Child holding the model; smoothed between simulation ticks.")]
        public Transform visual;

        [Header("Behaviour")]
        [Tooltip("Jump when Jump() is called on the ground.")]
        public bool handleJump = true;
        [Tooltip("Crouch while Crouch(true).")]
        public bool handleStance = true;
        [Tooltip("Turn towards the move direction when Look() gives none.")]
        public bool faceMoveDirection = true;
        [Tooltip("Mode to start in; empty = the set's default.")]
        public string startMode;

        [Header("Gravity")]
        [Tooltip("Use the project's physics gravity; off uses the custom gravity below.")]
        public bool useProjectGravity = true;
        [Tooltip("Gravity in meters per second squared, used when project gravity is off.")]
        public Vector3 customGravity = new Vector3(0, -9.81f, 0);

        [Header("Planar constraint")]
        [Tooltip("Keep the character on a plane, for side-scrolling movement.")]
        public bool planar;
        [Tooltip("Normal of the plane the character is kept on; movement along it is removed.")]
        public Vector3 planeNormal = Vector3.right;

        [Header("Root motion")]
        [Tooltip("Move the character with the Animator's root motion instead of only its own movement.")]
        public bool useRootMotion;
        [Tooltip("Animator whose root motion moves the character.")]
        public Animator rootMotionAnimator;
        [Tooltip("Multiplier on the animation's root motion; 1 is unchanged, 2 moves twice as far.")]
        [AgesUnit("×"), Min(0)] public float rootMotionScale = 1f;

#if AGES_INPUT_SYSTEM
        [Header("Input System (optional)")]
        [Tooltip("Input action that gives the move direction.")]
        public InputActionReference moveAction;
        [Tooltip("Input action that makes the character jump.")]
        public InputActionReference jumpAction;
        [Tooltip("Input action that makes the character crouch.")]
        public InputActionReference crouchAction;
        [Tooltip("Move input is relative to this (a camera). Empty: world space.")]
        public Transform inputSpace;
#endif

        // ------------------------------------------------------------- runtime state

        public AgesMoveCharacter Handle { get; internal set; }
        public AgesMoveRole Role { get; private set; }
        // False when another peer's inputs drive the character.
        internal bool LocalInput { get; private set; } = true;
        public bool IsRegistered => Handle.id != 0;
        /// <summary>The simulation state after the last tick.</summary>
        public AgesMoveSyncState State { get; internal set; }
        /// <summary>Capsule centre in the simulation.</summary>
        public Vector3 Position => IsRegistered ? State.position.ToUnity() : CapsuleCentre();
        public Vector3 Velocity => State.velocity.ToUnity();
        public bool IsGrounded => (State.flags & AgesMoveH.AGES_MOVE_SYNC_ON_GROUND) != 0;
        public bool IsCrouched => (State.flags & AgesMoveH.AGES_MOVE_SYNC_CROUCHED) != 0;
        /// <summary>Name of the active mode.</summary>
        public string Mode => ModeName(State.mode);

        /// <summary>The state after an earlier tick still in the world's history.</summary>
        public bool TryGetState(long tick, out AgesMoveSyncState state)
        {
            state = default;
            if (!IsRegistered || !MoveSystem.Handle.IsAttached) return false;
            fixed (AgesMoveSyncState* into = &state)
                return MoveSystem.Handle.Api.history_read(MoveSystem.Handle.Context, Handle, tick, into) >= 0;
        }

        public string ModeName(uint id)
        {
            if (movementSet != null)
                foreach (var m in movementSet.modes)
                    if (m != null && AgesMoveConvert.Name(m.name) == id) return m.name;
            return id == 0 ? "" : $"#{id:x8}";
        }

        public event Action<string, string> ModeChanged;
        public event Action Landed;
        public event Action Jumped;
        public event Action<AgesMoveHit, Vector3> Impact;
        public event Action<bool> CrouchChanged;
        public event Action<uint> LayeredMoveEnded;
        public event Action<bool> Teleported;
        public event Action<AgesMoveEvent> MoveEvent;

        internal CapsuleCollider Capsule { get; private set; }
        internal Rigidbody Body { get; private set; }
        // The visual child's rest pose relative to this transform.
        internal Vector3 VisualOffset;
        internal Quaternion VisualRotation = Quaternion.identity;
        float _standHeight, _standRadius;
        Vector3 _standCenter;

        Vector3 _move, _look;
        int _moveType = AgesMoveH.AGES_MOVE_INPUT_DIRECTIONAL;
        Quaternion _control = Quaternion.identity;
        bool _jumpHeld, _jumpPressed, _wantsCrouch;
        uint _buttons;
        Vector3 _rootMove;
        Quaternion _rootTurn = Quaternion.identity;
        bool _hasRootMotion;
        bool _rootMoveQueued;
        readonly List<Action> _pending = new List<Action>();

        // ------------------------------------------------------------------- input

        /// <summary>
        /// Intent in world space, magnitude 0..1 of top speed; holds until changed. (A set
        /// with analogSpeedProportional off walks far slower below full length.)
        /// </summary>
        public void Move(Vector3 intent)
        {
            _move = Vector3.ClampMagnitude(intent, 1f);
            _moveType = AgesMoveH.AGES_MOVE_INPUT_DIRECTIONAL;
        }

        /// <summary>A desired velocity in m/s (for path following and AI).</summary>
        public void MoveVelocity(Vector3 velocity)
        {
            _move = velocity;
            _moveType = AgesMoveH.AGES_MOVE_INPUT_VELOCITY;
        }

        /// <summary>Face this direction. Zero: keep facing (or follow the move).</summary>
        public void Look(Vector3 direction)
        {
            _look = direction;
            if (direction.sqrMagnitude > 1e-6f) _control = Quaternion.LookRotation(direction, transform.up);
        }

        /// <summary>Press jump for the next tick.</summary>
        public void Jump() => _jumpPressed = true;

        /// <summary>Whether jump is held down.</summary>
        public void SetJumpHeld(bool held) => _jumpHeld = held;

        public void Crouch(bool wants) => _wantsCrouch = wants;

        /// <summary>Your own bits, kept in history and sent over the network.</summary>
        public void SetButtons(uint buttons) => _buttons = buttons;

        /// <summary>Called by the root motion relay with the animator's world deltas.</summary>
        public void AddRootMotion(Vector3 deltaPosition, Quaternion deltaRotation)
        {
            Quaternion inverse = Quaternion.Inverse(transform.rotation);
            _rootMove += inverse * deltaPosition * rootMotionScale;
            _rootTurn = inverse * deltaRotation * transform.rotation * _rootTurn;
            _hasRootMotion = true;
        }

        internal AgesMoveInput ConsumeInput()
        {
            Vector3 look = _look;
            if (look.sqrMagnitude < 1e-6f && faceMoveDirection && _move.sqrMagnitude > 1e-4f) look = _move;
            uint flags = 0;
            if (_jumpPressed) flags |= AgesMoveH.AGES_MOVE_INPUT_JUMP_JUST_PRESSED | AgesMoveH.AGES_MOVE_INPUT_JUMP_PRESSED;
            if (_jumpHeld) flags |= AgesMoveH.AGES_MOVE_INPUT_JUMP_PRESSED;
            if (_wantsCrouch) flags |= AgesMoveH.AGES_MOVE_INPUT_WANTS_CROUCH;
            if (_hasRootMotion) flags |= AgesMoveH.AGES_MOVE_INPUT_HAS_ROOT_MOTION;
            var input = new AgesMoveInput
            {
                move_input = _move.ToAges(), move_input_type = _moveType, orientation_intent = look.normalized.ToAges(), flags = flags,
                control_rotation = _control.ToAges(), root_motion_translation = _rootMove.ToAges(),
                root_motion_rotation = _rootTurn.ToAges(), buttons = _buttons,
            };
            _jumpPressed = false;
            _rootMove = Vector3.zero;
            _rootTurn = Quaternion.identity;
            _hasRootMotion = false;
            return input;
        }

        // ---------------------------------------------------------------- commands

        /// <summary>Queue a layered move preset. Returns its id (0 before the motor has joined).</summary>
        public uint QueueMove(AgesLayeredMoveAsset move)
        {
            if (move == null) return 0;
            var buffer = new AgesParamsBuffer();
            if (!move.Write(ref buffer)) return 0;
            if (!IsRegistered)
            {
                _pending.Add(() => QueueMove(move));
                return 0;
            }
            return Send(AgesMoveH.AGES_MOVE_CMD_LAYERED_MOVE, (int)move.kind, buffer.bytes, AgesMoveConvert.TagOf(move.tag));
        }

        /// <summary>Throw the character: replaces its velocity and switches to forceMode.</summary>
        public uint Launch(Vector3 velocity, string forceMode = "falling") => Queue(AgesMoveH.AGES_MOVE_LAYERED_LAUNCH,
            new AgesMoveLaunchParams
            {
                common = Common(0f, AgesMixMode.OverrideVelocity, 10), launch_velocity = velocity.ToAges(),
                force_mode = AgesMoveConvert.Name(forceMode),
            }, 0);

        /// <summary>Hold a world velocity for a duration, then keep (at most) maxExitSpeed of it.</summary>
        public uint Dash(Vector3 velocity, float duration, float maxExitSpeed = 8f)
        {
            var common = Common(duration, AgesMixMode.OverrideAll, 8);
            common.finish_velocity_mode = (int)AgesFinishVelocity.ClampVelocity;
            common.finish_clamp_velocity = maxExitSpeed;
            return Queue(AgesMoveH.AGES_MOVE_LAYERED_LINEAR_VELOCITY,
                new AgesMoveLinearVelocityParams { common = common, velocity = velocity.ToAges() }, AgesCore.TagId("Move.Dash"));
        }

        /// <summary>Allow extra jumps in the air until the character lands.</summary>
        public uint MultiJump(int airJumps, float upwardsSpeed) => Queue(AgesMoveH.AGES_MOVE_LAYERED_MULTI_JUMP,
            new AgesMoveMultiJumpParams
            {
                common = Common(-1f, AgesMixMode.OverrideVelocity, 6), maximum_in_air_jumps = airJumps, upwards_speed = upwardsSpeed,
            }, 0);

        /// <summary>Move the capsule so the transform ends at `position`. Refused if blocked.</summary>
        public void Teleport(Vector3 position, Quaternion? rotation = null)
        {
            Quaternion q = rotation ?? transform.rotation;
            Effect(AgesMoveH.AGES_MOVE_EFFECT_TELEPORT, new AgesMoveTeleportParams
            {
                target_location = (position + q * Vector3.Scale(Capsule.center, transform.lossyScale)).ToAges(),
                use_actor_rotation = rotation.HasValue ? 0u : 1u, target_rotation = q.ToAges(),
            });
        }

        /// <summary>Replace (or add to) the velocity once.</summary>
        public void ApplyVelocity(Vector3 velocity, bool additive = false, string forceMode = "") =>
            Effect(AgesMoveH.AGES_MOVE_EFFECT_APPLY_VELOCITY, new AgesMoveApplyVelocityParams
            {
                velocity = velocity.ToAges(), additive = additive ? 1u : 0u, force_mode = AgesMoveConvert.Name(forceMode),
            });

        public uint AddCrouchModifier()
        {
            if (!IsRegistered) return 0;
            var buffer = new AgesParamsBuffer();
            buffer.Set(new AgesMoveStanceParams { stance = AgesMoveH.AGES_MOVE_STANCE_CROUCH });
            return Send(AgesMoveH.AGES_MOVE_CMD_MODIFIER_ADD, AgesMoveH.AGES_MOVE_MODIFIER_STANCE, buffer.bytes, 0);
        }

        public void CancelModifier(uint id)
        {
            var command = new AgesMoveCommand { type = AgesMoveH.AGES_MOVE_CMD_MODIFIER_CANCEL, target = id };
            Send(ref command);
        }

        /// <summary>Cancel every move and modifier carrying a tag (parents match: "Move" cancels "Move.Dash").</summary>
        public void CancelTag(string tag)
        {
            var command = new AgesMoveCommand { type = AgesMoveH.AGES_MOVE_CMD_CANCEL_TAG, tag = AgesCore.TagId(tag) };
            Send(ref command);
        }

        public void SetMode(string mode, bool immediately = false)
        {
            if (!IsRegistered)
            {
                _pending.Add(() => SetMode(mode, immediately));
                return;
            }
            var command = new AgesMoveCommand
            {
                type = AgesMoveH.AGES_MOVE_CMD_SET_MODE, mode = AgesMoveConvert.Name(mode),
                flags = immediately ? AgesMoveH.AGES_MOVE_CMDF_IMMEDIATE : 0u,
            };
            Send(ref command);
        }

        static AgesMoveLayeredCommon Common(float duration, AgesMixMode mix, uint priority) => new AgesMoveLayeredCommon
        {
            duration = duration, mix_mode = (int)mix, priority = priority,
        };

        uint Queue<T>(int kind, T value, uint tag) where T : unmanaged
        {
            if (!IsRegistered)
            {
                _pending.Add(() => Queue(kind, value, tag));
                return 0;
            }
            var buffer = new AgesParamsBuffer();
            buffer.Set(value);
            return Send(AgesMoveH.AGES_MOVE_CMD_LAYERED_MOVE, kind, buffer.bytes, tag);
        }

        void Effect<T>(int kind, T value) where T : unmanaged
        {
            if (!IsRegistered)
            {
                _pending.Add(() => Effect(kind, value));
                return;
            }
            var buffer = new AgesParamsBuffer();
            buffer.Set(value);
            Send(AgesMoveH.AGES_MOVE_CMD_INSTANT_EFFECT, kind, buffer.bytes, 0);
        }

        uint Send(int type, int kind, byte* parameters, uint tag)
        {
            var command = new AgesMoveCommand { type = type, kind = kind, @params = parameters, tag = tag };
            return Send(ref command);
        }

        uint Send(ref AgesMoveCommand command)
        {
            if (!IsRegistered) return 0;
            command.character = Handle;
            command.tick = AgesMoveH.AGES_MOVE_NO_TICK;
            uint id = 0;
            MoveSystem.Handle.Complete();
            fixed (AgesMoveCommand* c = &command)
            {
                int r = MoveSystem.Handle.Api.commands_queue(MoveSystem.Handle.Context, c, 1, &id);
                if (r < 0) Debug.LogWarning($"[ages] {name}: command refused ({AgesCore.ResultName(r)})", this);
            }
            return id;
        }

        internal void FlushPending()
        {
            if (_pending.Count == 0) return;
            var actions = _pending.ToArray();
            _pending.Clear();
            foreach (var a in actions) a();
        }

        /// <summary>
        /// Set by a network adapter. `localInput` is false when the character's inputs
        /// arrive over the network. A joined character leaves and joins again.
        /// </summary>
        public void SetNetworkRole(AgesMoveRole role, bool localInput = true)
        {
            LocalInput = localInput && role != AgesMoveRole.Simulated;
            if (role == Role) return;
            Role = role;
            if (!IsRegistered || world == null) return;
            var joined = world;
            joined.Remove(this);
            joined.Add(this);
        }

        // ------------------------------------------------------------- lifecycle

        void Awake() => CacheCapsule();

        internal void CacheCapsule()
        {
            if (Capsule != null) return;
            Capsule = GetComponent<CapsuleCollider>();
            _standHeight = Capsule.height;
            _standRadius = Capsule.radius;
            _standCenter = Capsule.center;
            // TryGetComponent: in the editor GetComponent returns a stand-in for a missing one.
            Body = TryGetComponent(out Rigidbody body) ? body : null;
            if (visual != null)
            {
                VisualOffset = visual.localPosition;
                VisualRotation = visual.localRotation;
            }
        }

        void OnEnable()
        {
            CacheCapsule();
            if (Application.isPlaying) AgesMotionWorld.For(this).Add(this);
        }

        void OnDisable()
        {
            if (world != null) world.Remove(this);
            if (Capsule != null)
            {
                Capsule.height = _standHeight;
                Capsule.center = _standCenter;
            }
        }

#if AGES_INPUT_SYSTEM
        void Update()
        {
            if (moveAction != null && moveAction.action != null)
            {
                Vector2 v = moveAction.action.ReadValue<Vector2>();
                Vector3 intent = new Vector3(v.x, 0, v.y);
                if (inputSpace != null) intent = Quaternion.Euler(0, inputSpace.eulerAngles.y, 0) * intent;
                Move(intent);
            }
            if (jumpAction != null && jumpAction.action != null)
            {
                if (jumpAction.action.WasPressedThisFrame()) Jump();
                SetJumpHeld(jumpAction.action.IsPressed());
            }
            if (crouchAction != null && crouchAction.action != null) Crouch(crouchAction.action.IsPressed());
        }
#endif

        Vector3 CapsuleCentre()
        {
            var c = Capsule != null ? Capsule : GetComponent<CapsuleCollider>();
            return transform.position + transform.rotation * Vector3.Scale(c.center, transform.lossyScale);
        }

        internal AgesMoveCharacterDesc Describe(uint channel)
        {
            CacheCapsule();
            Vector3 gravity = useProjectGravity ? Physics.gravity : customGravity;
            Vector3 up = gravity.sqrMagnitude > 1e-6f ? -gravity.normalized : Vector3.up;
            Vector3 forward = Vector3.ProjectOnPlane(transform.forward, up);
            Quaternion upright = forward.sqrMagnitude > 1e-6f ? Quaternion.LookRotation(forward, up) : Quaternion.identity;
            Vector3 s = transform.lossyScale;
            float radius = _standRadius * Mathf.Max(Mathf.Abs(s.x), Mathf.Abs(s.z));
            float half = Mathf.Max(_standHeight * Mathf.Abs(s.y) * 0.5f, radius);
            uint flags = (handleJump ? AgesMoveH.AGES_MOVE_CHAR_HANDLE_JUMP : 0u) |
                         (handleStance ? AgesMoveH.AGES_MOVE_CHAR_HANDLE_STANCE : 0u) | (planar ? AgesMoveH.AGES_MOVE_CHAR_PLANAR : 0u);
            return new AgesMoveCharacterDesc
            {
                size = (uint)sizeof(AgesMoveCharacterDesc), version = AgesMoveH.AGES_MOVE_CHARACTER_DESC_VERSION,
                set_id = movementSet.Id, user = EntityId.ToULong(GetEntityId()),
                capsule = new AgesMoveCapsule { radius = radius, half_height = half },
                role = (int)Role, flags = flags,
                position = CapsuleCentre().ToAges(), start_mode = AgesMoveConvert.Name(startMode),
                orientation = upright.ToAges(), channel = channel, gravity = gravity.ToAges(),
                plane_normal = planeNormal.normalized.ToAges(), plane_origin = CapsuleCentre().ToAges(),
            };
        }

        /// <summary>The transform and collider after a tick.</summary>
        internal void Apply(in AgesMoveSyncState state)
        {
            var body = Body;
            bool wasCrouched = IsCrouched;
            State = state;
            if (IsCrouched != wasCrouched) FitCapsule();
            Quaternion rotation = state.orientation.ToUnity();
            Vector3 position = state.position.ToUnity() - rotation * Vector3.Scale(Capsule.center, transform.lossyScale);
            if (!ReferenceEquals(body, null) && body.isKinematic && Application.isPlaying)
            {
                body.MovePosition(position);
                body.MoveRotation(rotation);
            }
            transform.SetPositionAndRotation(position, rotation);
        }

        /// <summary>Crouching shrinks the collider from the top; the feet stay where they are.</summary>
        void FitCapsule()
        {
            if (!IsCrouched || movementSet == null)
            {
                Capsule.height = _standHeight;
                Capsule.center = _standCenter;
                return;
            }
            float height = movementSet.stance.crouchHalfHeight * 2f / Mathf.Max(0.0001f, Mathf.Abs(transform.lossyScale.y));
            height = Mathf.Min(height, _standHeight);
            Capsule.center = _standCenter - Vector3.up * ((_standHeight - height) * 0.5f);
            Capsule.height = height;
        }

        internal void Dispatch(in AgesMoveEvent e)
        {
            MoveEvent?.Invoke(e);
            switch (e.kind)
            {
                case AgesMoveH.AGES_MOVE_EVENT_MODE_CHANGED:
                    ModeChanged?.Invoke(ModeName(e.a), ModeName(e.b));
                    if (IsGrounded && Mode == ModeName(e.b) && movementSet != null &&
                        ModeName(e.a) == movementSet.common.airMode) Landed?.Invoke();
                    break;
                case AgesMoveH.AGES_MOVE_EVENT_IMPACT: Impact?.Invoke(e.hit, e.v0.ToUnity()); break;
                case AgesMoveH.AGES_MOVE_EVENT_JUMPED: Jumped?.Invoke(); break;
                case AgesMoveH.AGES_MOVE_EVENT_STANCE_CHANGED: CrouchChanged?.Invoke(e.a == AgesMoveH.AGES_MOVE_STANCE_CROUCH); break;
                case AgesMoveH.AGES_MOVE_EVENT_LAYERED_MOVE_ENDED: LayeredMoveEnded?.Invoke(e.a); break;
                case AgesMoveH.AGES_MOVE_EVENT_TELEPORT_SUCCEEDED: Teleported?.Invoke(true); break;
                case AgesMoveH.AGES_MOVE_EVENT_TELEPORT_FAILED: Teleported?.Invoke(false); break;
            }
        }

        internal void JoinRootMotion()
        {
            if (!useRootMotion) return;
            if (rootMotionAnimator != null && rootMotionAnimator.gameObject.GetComponent<AgesRootMotionRelay>() == null)
                rootMotionAnimator.gameObject.AddComponent<AgesRootMotionRelay>().motor = this;
            if (_rootMoveQueued) return;
            _rootMoveQueued = true;
            Queue(AgesMoveH.AGES_MOVE_LAYERED_ROOT_MOTION,
                new AgesMoveRootMotionParams { common = Common(-1f, AgesMixMode.OverrideVelocity, 4), scale = 1f }, 0);
        }

        internal void Left()
        {
            Handle = default;
            State = default;
            _rootMoveQueued = false;
        }
    }
}
