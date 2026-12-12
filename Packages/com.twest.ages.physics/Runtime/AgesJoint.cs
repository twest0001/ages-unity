// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Physics
{
    public enum AgesJointPreset { Fixed, Hinge, Ball, Slider, ConeTwist, Custom }

    public enum AgesJointMotion
    {
        Free = AgesPhysH.AGES_PHYS_MOTION_FREE,
        Limited = AgesPhysH.AGES_PHYS_MOTION_LIMITED,
        Locked = AgesPhysH.AGES_PHYS_MOTION_LOCKED,
    }

    public enum AgesAngularDrive { None, Slerp, TwistAndSwing }

    /// <summary>
    /// Joins the AGES body on this object (the child) to another AGES body or to the
    /// world. The joint frame's X axis is the twist and hinge axis and the slider
    /// direction; swing 1 turns about Z, swing 2 about Y.
    /// </summary>
    [AddComponentMenu("AGES/Physics/AGES Joint")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Joint.png")]
    public sealed class AgesJoint : MonoBehaviour
    {
        [Tooltip("Joint type: fixed, hinge, ball, slider, cone twist, or custom; it sets the motion defaults.")]
        public AgesJointPreset preset = AgesJointPreset.Hinge;
        [Tooltip("The other body. None: joined to the world.")] public AgesBody connectedBody;
        [Tooltip("Joint position in this object's space.")] public Vector3 anchor;
        [Tooltip("Frame X in this object's space: hinge, twist and slide axis.")] public Vector3 axis = Vector3.right;
        [Tooltip("Frame Y in this object's space.")] public Vector3 secondaryAxis = Vector3.up;
        [Tooltip("Take the connected anchor from the pose when the joint is made.")] public bool autoConnectedAnchor = true;
        [Tooltip("Joint position in the connected body's space (world space with no body).")] public Vector3 connectedAnchor;

        [Tooltip("Hinge and slider: stop at the limits.")] public bool useLimits;
        [Tooltip("Whether motion along each axis is locked, limited, or free.")]
        public AgesJointMotion xMotion = AgesJointMotion.Locked, yMotion = AgesJointMotion.Locked, zMotion = AgesJointMotion.Locked;
        [Tooltip("Whether twist and each swing rotation is locked, limited, or free.")]
        public AgesJointMotion twistMotion = AgesJointMotion.Free, swing1Motion = AgesJointMotion.Free, swing2Motion = AgesJointMotion.Free;
        [Min(0), Tooltip("m")] public float linearLimit = 0.5f;
        [Range(0, 180), Tooltip("Degrees either side of the rest angle.")] public float twistLimit = 45f;
        [Range(0, 180), Tooltip("Degrees, about frame Z.")] public float swing1Limit = 45f;
        [Range(0, 180), Tooltip("Degrees, about frame Y.")] public float swing2Limit = 45f;
        [Tooltip("Twist angle, relative to the starting pose, that the twist limits are centered on (degrees).")]
        public float twistCenter;
        [Tooltip("Let limits give under load like a spring instead of stopping hard.")]
        public bool softLimits;
        [Min(0)] public float limitStiffness = 100f;
        [Min(0)] public float limitDamping = 10f;
        [Range(0, 1)] public float limitBounce;

        [Tooltip("Spring and damper pulling along the frame axes towards Target Position.")] public bool linearDrive;
        [Tooltip("Position the linear drive pulls toward, in meters along the frame axes.")]
        public Vector3 targetPosition;
        [Tooltip("Velocity the linear drive aims for, in meters per second along the frame axes.")]
        public Vector3 targetVelocity;
        [Min(0)] public float linearSpring = 100f;
        [Min(0)] public float linearDamper = 10f;
        [Min(0), Tooltip("0 = unlimited.")] public float linearMaxForce;

        [Tooltip("Rotation drive mode: none, slerp toward the target, or separate twist and swing.")]
        public AgesAngularDrive angularDrive = AgesAngularDrive.None;
        [Tooltip("Target rotation of the child frame relative to the parent frame, degrees.")] public Vector3 targetRotation;
        [Tooltip("rad/s about the frame axes (X = twist: a hinge motor).")] public Vector3 targetAngularVelocity;
        [Min(0)] public float angularSpring;
        [Min(0)] public float angularDamper = 20f;
        [Min(0), Tooltip("0 = unlimited.")] public float angularMaxTorque;
        [Tooltip("Spring and damper act as accelerations, so tuning does not depend on mass.")] public bool driveIsAcceleration = true;

        [Min(0), Tooltip("N. 0 = unbreakable.")] public float breakForce;
        [Min(0), Tooltip("N·m. 0 = unbreakable.")] public float breakTorque;
        [Tooltip("Snap drifted joints back each step.")] public bool projection = true;
        [Tooltip("The two bodies collide with each other.")] public bool enableCollision;

        [Tooltip("Raised when the joint breaks.")]
        public UnityEvent onBroken = new UnityEvent();
        /// <summary>Raised when the joint breaks; it stays in place, disabled.</summary>
        public event Action<AgesJoint> broken;

        internal AgesPhysicsWorld World;
        internal AgesPhysJoint Handle;
        internal bool Failed;
        bool _framesCached;
        AgesTransform _frame0, _frame1;

        public bool IsBroken { get; private set; }
        public AgesBody Body => GetComponent<AgesBody>();
        public bool IsCreated => Handle.id != 0;

        internal void RaiseBroken()
        {
            IsBroken = true;
            try
            {
                broken?.Invoke(this);
                onBroken.Invoke();
            }
            catch (Exception e) { Debug.LogException(e, this); }
        }

        internal void Detached()
        {
            World = null;
            Handle = default;
            Failed = false;
        }

        internal bool BodiesAlive()
        {
            var body = Body;
            return body != null && body.IsCreated && (connectedBody == null || connectedBody.IsCreated);
        }

        /// <summary>The joint frames in the bodies' (unscaled) spaces, from the current pose.</summary>
        public void ComputeFrames(out Pose child, out Pose parent)
        {
            var t = transform;
            var worldAnchor = t.TransformPoint(anchor);
            var x = t.TransformDirection(axis.sqrMagnitude > 1e-8f ? axis : Vector3.right).normalized;
            var y = t.TransformDirection(secondaryAxis.sqrMagnitude > 1e-8f ? secondaryAxis : Vector3.up);
            Vector3.OrthoNormalize(ref x, ref y);
            var frame = Quaternion.LookRotation(Vector3.Cross(x, y), y);

            var inverse0 = Quaternion.Inverse(t.rotation);
            child = new Pose(inverse0 * (worldAnchor - t.position), inverse0 * frame);

            if (connectedBody != null)
            {
                var c = connectedBody.transform;
                var other = autoConnectedAnchor ? worldAnchor : c.TransformPoint(connectedAnchor);
                var inverse1 = Quaternion.Inverse(c.rotation);
                parent = new Pose(inverse1 * (other - c.position), inverse1 * frame);
            }
            else parent = new Pose(autoConnectedAnchor ? worldAnchor : connectedAnchor, frame);
            // Limits are symmetric about the parent frame: turn it to put them off-centre.
            if (twistCenter != 0) parent.rotation = parent.rotation * Quaternion.AngleAxis(twistCenter, Vector3.right);
        }

        public void Motions(out AgesJointMotion x, out AgesJointMotion y, out AgesJointMotion z,
                            out AgesJointMotion twist, out AgesJointMotion swing1, out AgesJointMotion swing2)
        {
            const AgesJointMotion Free = AgesJointMotion.Free, Limited = AgesJointMotion.Limited, Locked = AgesJointMotion.Locked;
            x = y = z = Locked;
            twist = swing1 = swing2 = Locked;
            switch (preset)
            {
                case AgesJointPreset.Fixed: break;
                case AgesJointPreset.Hinge: twist = useLimits ? Limited : Free; break;
                case AgesJointPreset.Ball: twist = swing1 = swing2 = Free; break;
                case AgesJointPreset.Slider: x = useLimits ? Limited : Free; break;
                case AgesJointPreset.ConeTwist: twist = swing1 = swing2 = Limited; break;
                default:
                    x = xMotion; y = yMotion; z = zMotion;
                    twist = twistMotion; swing1 = swing1Motion; swing2 = swing2Motion;
                    break;
            }
        }

        internal bool TryDesc(out AgesPhysJointDesc desc)
        {
            desc = default;
            var body = Body;
            if (body == null)
            {
                Debug.LogError($"[ages:phys] joint on '{name}' needs an AGES Body on the same object", this);
                Failed = true;
                return false;
            }
            if (!body.IsCreated || (connectedBody != null && !connectedBody.IsCreated)) return false;
            if (connectedBody != null && connectedBody.World != body.World) return false;

            if (!_framesCached)
            {
                ComputeFrames(out var child, out var parent);
                _frame0 = AgesConvert.ToAges(child.position, child.rotation);
                _frame1 = AgesConvert.ToAges(parent.position, parent.rotation);
                _framesCached = true;
            }

            Motions(out var x, out var y, out var z, out var twist, out var swing1, out var swing2);
            uint flags = AgesPhysH.AGES_PHYS_JOINT_LINEAR_SOLVER | AgesPhysH.AGES_PHYS_JOINT_MASS_CONDITIONING;
            if (enableCollision) flags |= AgesPhysH.AGES_PHYS_JOINT_COLLISION;
            if (projection) flags |= AgesPhysH.AGES_PHYS_JOINT_PROJECTION;
            if (softLimits)
                flags |= AgesPhysH.AGES_PHYS_JOINT_SOFT_LINEAR | AgesPhysH.AGES_PHYS_JOINT_SOFT_TWIST | AgesPhysH.AGES_PHYS_JOINT_SOFT_SWING |
                         AgesPhysH.AGES_PHYS_JOINT_SOFT_LINEAR_ACCEL | AgesPhysH.AGES_PHYS_JOINT_SOFT_ANGULAR_ACCEL;
            if (linearDrive)
            {
                if (linearSpring > 0)
                    flags |= AgesPhysH.AGES_PHYS_JOINT_LIN_POS_DRIVE_X | AgesPhysH.AGES_PHYS_JOINT_LIN_POS_DRIVE_Y | AgesPhysH.AGES_PHYS_JOINT_LIN_POS_DRIVE_Z;
                if (linearDamper > 0)
                    flags |= AgesPhysH.AGES_PHYS_JOINT_LIN_VEL_DRIVE_X | AgesPhysH.AGES_PHYS_JOINT_LIN_VEL_DRIVE_Y | AgesPhysH.AGES_PHYS_JOINT_LIN_VEL_DRIVE_Z;
                if (driveIsAcceleration) flags |= AgesPhysH.AGES_PHYS_JOINT_LIN_DRIVE_ACCEL;
            }
            if (angularDrive == AgesAngularDrive.Slerp)
            {
                if (angularSpring > 0) flags |= AgesPhysH.AGES_PHYS_JOINT_ANG_SLERP_POS;
                if (angularDamper > 0) flags |= AgesPhysH.AGES_PHYS_JOINT_ANG_SLERP_VEL;
            }
            else if (angularDrive == AgesAngularDrive.TwistAndSwing)
            {
                if (angularSpring > 0) flags |= AgesPhysH.AGES_PHYS_JOINT_ANG_TWIST_POS | AgesPhysH.AGES_PHYS_JOINT_ANG_SWING_POS;
                if (angularDamper > 0) flags |= AgesPhysH.AGES_PHYS_JOINT_ANG_TWIST_VEL | AgesPhysH.AGES_PHYS_JOINT_ANG_SWING_VEL;
            }
            if (angularDrive != AgesAngularDrive.None && driveIsAcceleration) flags |= AgesPhysH.AGES_PHYS_JOINT_ANG_DRIVE_ACCEL;

            desc = new AgesPhysJointDesc
            {
                size = (uint)Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf<AgesPhysJointDesc>(),
                version = AgesPhysH.AGES_PHYS_JOINT_DESC_VERSION,
                body0 = body.Handle,
                body1 = connectedBody != null ? connectedBody.Handle : default,
                frame0 = _frame0,
                frame1 = _frame1,
                flags = flags,
                linear_limit = linearLimit,
                angular_limits = (new Vector3(twistLimit, swing1Limit, swing2Limit) * Mathf.Deg2Rad).ToAges(),
                stiffness = 1f,
                linear_projection = 1f,
                parent_inv_mass_scale = 1f,
                soft_linear_stiffness = limitStiffness,
                soft_linear_damping = limitDamping,
                soft_twist_stiffness = limitStiffness,
                soft_twist_damping = limitDamping,
                soft_swing_stiffness = limitStiffness,
                soft_swing_damping = limitDamping,
                linear_restitution = limitBounce,
                twist_restitution = limitBounce,
                swing_restitution = limitBounce,
                linear_drive_position = targetPosition.ToAges(),
                linear_drive_velocity = targetVelocity.ToAges(),
                linear_drive_stiffness = (Vector3.one * linearSpring).ToAges(),
                linear_drive_damping = (Vector3.one * linearDamper).ToAges(),
                linear_drive_max_force = (Vector3.one * linearMaxForce).ToAges(),
                angular_drive_position = Quaternion.Euler(targetRotation).ToAges(),
                angular_drive_velocity = targetAngularVelocity.ToAges(),
                angular_drive_stiffness = (Vector3.one * angularSpring).ToAges(),
                angular_drive_damping = (Vector3.one * angularDamper).ToAges(),
                angular_drive_max_torque = (Vector3.one * angularMaxTorque).ToAges(),
                linear_break_force = breakForce,
                angular_break_torque = breakTorque,
            };
            unsafe
            {
                desc.linear_motion[0] = (int)x;
                desc.linear_motion[1] = (int)y;
                desc.linear_motion[2] = (int)z;
                desc.angular_motion[0] = (int)twist;
                desc.angular_motion[1] = (int)swing1;
                desc.angular_motion[2] = (int)swing2;
            }
            return true;
        }

        /// <summary>
        /// Moves the drive targets for the next step (ragdoll and motor hot path):
        /// position in the parent frame, rotation of the child frame relative to it.
        /// </summary>
        public void SetDriveTarget(Vector3 position, Quaternion rotation)
        {
            targetPosition = position;
            targetRotation = rotation.eulerAngles;
            if (World == null || !IsCreated) return;
            World.QueueTarget(new AgesPhysJointTarget
            {
                joint = Handle,
                mask = AgesPhysH.AGES_PHYS_TARGET_LINEAR_POSITION | AgesPhysH.AGES_PHYS_TARGET_ANGULAR_POSITION,
                linear_position = position.ToAges(),
                angular_position = rotation.normalized.ToAges(),
            });
        }

        public void SetDriveVelocity(Vector3 linear, Vector3 angular)
        {
            targetVelocity = linear;
            targetAngularVelocity = angular;
            if (World == null || !IsCreated) return;
            World.QueueTarget(new AgesPhysJointTarget
            {
                joint = Handle,
                mask = AgesPhysH.AGES_PHYS_TARGET_LINEAR_VELOCITY | AgesPhysH.AGES_PHYS_TARGET_ANGULAR_VELOCITY,
                linear_velocity = linear.ToAges(),
                angular_velocity = angular.ToAges(),
            });
        }

        /// <summary>Applies edited settings to the live joint. Bodies and anchors are kept.</summary>
        public void Apply() => World?.UpdateJoint(this);

        /// <summary>Re-reads the anchors from the current pose (after editing anchors or bodies).</summary>
        public void Remake()
        {
            var world = World;
            if (world != null) world.Detach(this);
            _framesCached = false;
            IsBroken = false;
            if (world != null) world.AddJoint(this);
        }

        void OnEnable()
        {
            if (Application.isPlaying) AgesPhysicsWorld.Attach(this);
        }

        void OnDisable() => World?.Detach(this);

        void OnValidate() => Apply();
    }
}
