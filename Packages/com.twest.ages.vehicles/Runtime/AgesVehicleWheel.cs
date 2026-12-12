// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vehicles
{
    public enum AxleMode { Automatic, Front, Rear, None }

    /// <summary>
    /// One wheel of an <see cref="AgesWheeledVehicle"/>. The Transform's position in
    /// Edit mode is the wheel centre at rest. In Play mode the wheel (or
    /// <see cref="visual"/>) is moved for suspension, steering and spin, interpolated
    /// between fixed steps.
    /// </summary>
    [AddComponentMenu("AGES/Vehicles/Vehicle Wheel")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/AgesVehicleWheel.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class AgesVehicleWheel : MonoBehaviour
    {
        [Tooltip("The wheel type: radius, suspension, tyre and brakes.")]
        public WheelSetupAsset setup;
        [Tooltip("Automatic: front or rear from the position along the vehicle's length.")]
        public AxleMode axle = AxleMode.Automatic;
        [Tooltip("Moved instead of this Transform, if set. It must not be a parent of this Transform.")]
        public Transform visual;

        AgesWheeledVehicle _vehicle;
        Vector3 _restPosition;      // vehicle frame, metres
        Quaternion _restRotation;   // target relative to the vehicle
        Vector3 _restLocalPosition; // target relative to its parent, to restore
        Quaternion _restLocalRotation;
        Vector3 _prevPosition, _position;
        Quaternion _prevRotation = Quaternion.identity, _rotation = Quaternion.identity;
        bool _captured, _posed;
        AgesVehicleWheelState _state;

        Transform Target => visual != null ? visual : transform;

        public AgesWheeledVehicle Vehicle => _vehicle;
        /// <summary>Vehicle-local rest position in metres (valid while registered).</summary>
        public Vector3 RestPosition => _restPosition;
        /// <summary>The last step's state.</summary>
        public ref readonly AgesVehicleWheelState State => ref _state;
        public bool IsGrounded => (_state.flags & AgesVehicleH.AGES_VEHICLE_WHEEL_STATE_IN_CONTACT) != 0;
        public bool IsSlipping => (_state.flags & AgesVehicleH.AGES_VEHICLE_WHEEL_STATE_SLIPPING) != 0;
        public bool IsSkidding => (_state.flags & AgesVehicleH.AGES_VEHICLE_WHEEL_STATE_SKIDDING) != 0;
        public Vector3 ContactPoint => VehicleMath.ToVector(_state.contact_point);
        public Vector3 ContactForce => VehicleMath.ToVector(_state.contact_force);
        /// <summary>Degrees, positive toward the right.</summary>
        public float SteeringAngle => _state.steering_angle;
        /// <summary>Rad/s, positive rolling forward.</summary>
        public float AngularVelocity => _state.angular_velocity;
        /// <summary>0 = fully raised, 1 = fully dropped.</summary>
        public float SuspensionLength => _state.normalized_suspension_length;
        /// <summary>Metres above the rest position.</summary>
        public float SuspensionOffset => _state.suspension_offset;
        public float Load => _state.load;
        public uint Surface => _state.surface;

        internal void CaptureRest(AgesWheeledVehicle vehicle)
        {
            _vehicle = vehicle;
            if (!_captured)
            {
                var t = vehicle.transform;
                var target = Target;
                var inverse = Quaternion.Inverse(t.rotation);
                _restPosition = inverse * (transform.position - t.position);
                _restRotation = inverse * target.rotation;
                _restLocalPosition = target.localPosition;
                _restLocalRotation = target.localRotation;
                _captured = true;
            }
            _prevPosition = _position = _restPosition;
            _prevRotation = _rotation = Quaternion.identity;
            _state = default;
            _posed = false;
        }

        internal void Release()
        {
            if (_captured && _posed)
            {
                var target = Target;
                if (target != null) target.SetLocalPositionAndRotation(_restLocalPosition, _restLocalRotation);
            }
            _captured = _posed = false;
            _vehicle = null;
            _state = default;
        }

        internal void Push(in AgesVehicleWheelState state)
        {
            _state = state;
            _prevPosition = _position;
            _prevRotation = _rotation;
            _position = VehicleMath.ToVector(state.local.pos);
            _rotation = VehicleMath.ToQuaternion(state.local.rot);
            _posed = true;
        }

        /// <summary>Places the visual between the previous (0) and the last (1) step's pose.</summary>
        public void ApplyPose(float t)
        {
            if (!_posed || _vehicle == null) return;
            var root = _vehicle.transform;
            var position = Vector3.LerpUnclamped(_prevPosition, _position, t);
            var rotation = Quaternion.SlerpUnclamped(_prevRotation, _rotation, t);
            Target.SetPositionAndRotation(root.position + root.rotation * position, root.rotation * rotation * _restRotation);
        }

        void Update()
        {
            if (!_posed) return;
            float dt = Time.fixedDeltaTime;
            ApplyPose(dt > 0 ? Mathf.Clamp01((Time.time - Time.fixedTime) / dt) : 1f);
        }
    }
}
