// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Physics
{
    public enum AgesBodyType
    {
        Static = AgesPhysH.AGES_PHYS_BODY_STATIC,
        Kinematic = AgesPhysH.AGES_PHYS_BODY_KINEMATIC,
        Dynamic = AgesPhysH.AGES_PHYS_BODY_DYNAMIC,
    }

    public enum AgesInterpolation { None, Interpolate, Extrapolate }

    /// <summary>A contact or probe overlap, seen from the body that received the event.</summary>
    public struct AgesContact
    {
        public AgesCollider collider;      // this body's shape (null for mirrored geometry)
        public AgesCollider otherCollider;
        public Component other;            // the other side's component (AgesCollider, or a mirrored Unity collider)
        public AgesBody otherBody;         // null if the other side is static level geometry
        public Vector3 point;              // deepest point at begin
        public Vector3 normal;             // from the other side towards this body
        public float impulse;              // normal impulse of the step, kg·m/s
    }

    /// <summary>
    /// A body in the AGES physics world (the second physics world; Unity's Rigidbody and
    /// colliders do not see it). Colliders on this object and its children are its shapes.
    /// </summary>
    [AddComponentMenu("AGES/Physics/AGES Body")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Body.png")]
    public sealed unsafe class AgesBody : MonoBehaviour
    {
        [Tooltip("How the body moves: static, kinematic, or dynamic.")]
        [SerializeField] AgesBodyType type = AgesBodyType.Dynamic;
        [Tooltip("Compute mass and inertia from the shapes and their material densities.")]
        public bool autoMass = true;
        [Min(0.001f), Tooltip("Mass in kg, when not computed from the shapes.")] public float mass = 1f;
        [Tooltip("Use the center of mass below instead of the one computed from the shapes.")]
        public bool overrideCenterOfMass;
        [Tooltip("Center of mass in body space, m.")] public Vector3 centerOfMass;
        [Min(0), Tooltip("Linear damping per second.")] public float linearDamping;
        [Min(0), Tooltip("Angular damping per second.")] public float angularDamping = 0.05f;
        [Tooltip("Apply gravity to this body.")]
        public bool useGravity = true;
        [Min(0), Tooltip("m/s; 0 = unlimited.")] public float maxLinearSpeed;
        [Min(0), Tooltip("rad/s; 0 = unlimited.")] public float maxAngularSpeed = 50f;
        [Tooltip("Starting velocity in meters per second.")]
        public Vector3 initialVelocity;
        [Tooltip("Starting angular velocity in radians per second.")]
        public Vector3 initialAngularVelocity;
        [Tooltip("Smooth the visual motion between physics steps: none, interpolate, or extrapolate.")]
        public AgesInterpolation interpolation = AgesInterpolation.None;
        [Tooltip("Sweep fast bodies so they cannot tunnel through thin walls.")] public bool continuousCollision;
        [Tooltip("Cheaper speculative contacts for moderately fast bodies.")] public bool speculativeContacts;
        [Tooltip("Start the body asleep so it does not move until something touches it.")]
        public bool startAsleep;
        [Tooltip("Never put the body to sleep, even when it is at rest.")]
        public bool neverSleep;
        [Tooltip("Gyroscopic torque (spinning tops, thrown tools).")] public bool gyroscopic;
        [Tooltip("Stabilises long thin bodies and their joints.")] public bool inertiaConditioning = true;
        [Tooltip("Smooth contacts across mesh triangle edges.")] public bool smoothEdges = true;
        [Tooltip("0 collides with all, -1 with none, other values only with the same group and 0.")]
        public int collisionGroup;

        internal PhysBody Record;

        /// <summary>Contact begin/end and probe enter/exit, on the main thread after the step.</summary>
        public event Action<AgesContact> onContactBegin, onContactEnd, onProbeEnter, onProbeExit;

        internal bool WantsContacts => onContactBegin != null || onContactEnd != null || onProbeEnter != null || onProbeExit != null;

        internal void RaiseContactBegin(in AgesContact c) => onContactBegin?.Invoke(c);
        internal void RaiseContactEnd(in AgesContact c) => onContactEnd?.Invoke(c);
        internal void RaiseProbeEnter(in AgesContact c) => onProbeEnter?.Invoke(c);
        internal void RaiseProbeExit(in AgesContact c) => onProbeExit?.Invoke(c);

        public AgesPhysicsWorld World => Record?.World;
        public bool IsCreated => Record != null && Record.Created;
        public AgesPhysBody Handle => Record != null ? Record.Handle : default;

        public AgesBodyType Type
        {
            get => type;
            set
            {
                if (type == value) return;
                type = value;
                if (Record == null) return;
                Record.Type = (int)value;
                Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_TYPE, i = (int)value });
                Record.World.MarkDirty(Record); // mass and filters depend on the type
            }
        }

        public bool IsKinematic => type == AgesBodyType.Kinematic;

        internal uint Flags()
        {
            uint f = 0;
            if (continuousCollision) f |= AgesPhysH.AGES_PHYS_BODY_CCD;
            if (speculativeContacts) f |= AgesPhysH.AGES_PHYS_BODY_MACD;
            if (!useGravity) f |= AgesPhysH.AGES_PHYS_BODY_NO_GRAVITY;
            if (startAsleep) f |= AgesPhysH.AGES_PHYS_BODY_START_ASLEEP;
            if (neverSleep) f |= AgesPhysH.AGES_PHYS_BODY_NEVER_SLEEP;
            if (gyroscopic) f |= AgesPhysH.AGES_PHYS_BODY_GYROSCOPIC;
            if (inertiaConditioning) f |= AgesPhysH.AGES_PHYS_BODY_INERTIA_CONDITIONING;
            if (smoothEdges) f |= AgesPhysH.AGES_PHYS_BODY_SMOOTH_EDGES;
            if (!autoMass) f |= AgesPhysH.AGES_PHYS_BODY_EXPLICIT_MASS;
            if (overrideCenterOfMass) f |= AgesPhysH.AGES_PHYS_BODY_EXPLICIT_COM;
            return f;
        }

        void Command(AgesPhysBodyCmd cmd)
        {
            if (Record != null) Record.World.Enqueue(Record, cmd);
        }

        // ---- forces and velocities (names follow Rigidbody) ----------------------

        public void AddForce(Vector3 force, ForceMode mode = ForceMode.Force) => Command(ForceCommand(force, mode, false));

        public void AddRelativeForce(Vector3 force, ForceMode mode = ForceMode.Force) => AddForce(transform.rotation * force, mode);

        public void AddTorque(Vector3 torque, ForceMode mode = ForceMode.Force)
        {
            var c = new AgesPhysBodyCmd { v = torque.ToAges() };
            c.kind = mode == ForceMode.Force || mode == ForceMode.Acceleration
                ? AgesPhysH.AGES_PHYS_CMD_ADD_TORQUE : AgesPhysH.AGES_PHYS_CMD_ADD_ANGULAR_IMPULSE;
            if (mode == ForceMode.Acceleration || mode == ForceMode.VelocityChange) c.flags = AgesPhysH.AGES_PHYS_CMD_ACCELERATION;
            Command(c);
        }

        public void AddForceAtPosition(Vector3 force, Vector3 position, ForceMode mode = ForceMode.Force) =>
            Command(ForceCommand(force, mode, true, position));

        static AgesPhysBodyCmd ForceCommand(Vector3 v, ForceMode mode, bool atPoint, Vector3 point = default)
        {
            bool impulse = mode == ForceMode.Impulse || mode == ForceMode.VelocityChange;
            var c = new AgesPhysBodyCmd
            {
                kind = impulse
                    ? (atPoint ? AgesPhysH.AGES_PHYS_CMD_ADD_IMPULSE_AT : AgesPhysH.AGES_PHYS_CMD_ADD_IMPULSE)
                    : (atPoint ? AgesPhysH.AGES_PHYS_CMD_ADD_FORCE_AT : AgesPhysH.AGES_PHYS_CMD_ADD_FORCE),
                v = v.ToAges(),
                p = point.ToAges(),
            };
            if (mode == ForceMode.Acceleration || mode == ForceMode.VelocityChange) c.flags = AgesPhysH.AGES_PHYS_CMD_ACCELERATION;
            return c;
        }

        public Vector3 linearVelocity
        {
            get => TryGetState(out var s) ? s.linear_velocity.ToUnity() : initialVelocity;
            set
            {
                if (!IsCreated) initialVelocity = value;
                Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_LINEAR_VELOCITY, v = value.ToAges() });
            }
        }

        public Vector3 angularVelocity
        {
            get => TryGetState(out var s) ? s.angular_velocity.ToUnity() : initialAngularVelocity;
            set
            {
                if (!IsCreated) initialAngularVelocity = value;
                Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_ANGULAR_VELOCITY, v = value.ToAges() });
            }
        }

        /// <summary>Kinematic target: the body arrives at the end of the next step, pushing what is in the way.</summary>
        public void MovePosition(Vector3 position) => Target(position, transform.rotation);
        public void MoveRotation(Quaternion rotation) => Target(transform.position, rotation);

        public void Target(Vector3 position, Quaternion rotation)
        {
            if (!IsCreated)
            {
                transform.SetPositionAndRotation(position, rotation);
                return;
            }
            Command(new AgesPhysBodyCmd
            {
                kind = AgesPhysH.AGES_PHYS_CMD_SET_KINEMATIC_TARGET,
                p = position.ToAges(),
                q = rotation.normalized.ToAges(),
            });
        }

        /// <summary>Moves the body at once, without giving it velocity.</summary>
        public void Teleport(Vector3 position, Quaternion rotation)
        {
            transform.SetPositionAndRotation(position, rotation);
            if (Record != null) Record.World.Teleported(Record, position, rotation);
        }

        public void WakeUp() => Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_WAKE });
        public void Sleep() => Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SLEEP });

        public bool IsSleeping() => TryGetState(out var s) && (s.flags & AgesPhysH.AGES_PHYS_STATE_SLEEPING) != 0;

        public bool TryGetState(out AgesPhysBodyState state)
        {
            state = default;
            return Record != null && Record.World.TryGetState(Record, out state);
        }

        /// <summary>Mass, inertia, centre of mass and bounds as the library computed them.</summary>
        public bool TryGetInfo(out AgesPhysBodyInfo info)
        {
            info = default;
            return Record != null && Record.World.TryGetInfo(Record, out info);
        }

        void OnEnable()
        {
            if (Application.isPlaying) AgesPhysicsWorld.Attach(this);
        }

        void OnDisable() => Record?.World.Detach(this);

        void OnValidate()
        {
            if (Record == null || !Record.Created) return;
            Record.Type = (int)type;
            Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_TYPE, i = (int)type });
            Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_FLAGS, i = (int)Flags(), mask = uint.MaxValue });
            Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_MASS, f = autoMass ? 0f : mass });
            Command(new AgesPhysBodyCmd
            {
                kind = AgesPhysH.AGES_PHYS_CMD_SET_DAMPING,
                v = new Vector3(linearDamping, angularDamping, 0).ToAges(),
            });
            Command(new AgesPhysBodyCmd
            {
                kind = AgesPhysH.AGES_PHYS_CMD_SET_MAX_SPEED,
                v = new Vector3(maxLinearSpeed, maxAngularSpeed, 0).ToAges(),
            });
            Command(new AgesPhysBodyCmd { kind = AgesPhysH.AGES_PHYS_CMD_SET_COLLISION_GROUP, i = collisionGroup });
            Record.World.UpdateInterpolation(Record);
        }
    }
}
