// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Vehicles;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>Which physics drives the vehicle.</summary>
    public enum VehicleBackend
    {
        [Tooltip("AGES vehicle physics: tyre model, suspension, engine and gearbox.")] AgesVehicles,
        [Tooltip("Unity wheel colliders: simpler, needs no native library.")] WheelColliders,
    }

    /// <summary>A wheel of a wheel-collider vehicle and the model that follows it.</summary>
    [Serializable]
    public sealed class VehicleWheelBinding
    {
        public WheelCollider collider;
        [Tooltip("The wheel model moved to the collider's pose.")] public Transform visual;
        public bool steering, drive, brake, handbrake;
        [NonSerialized] public Quaternion visualRest;
        [NonSerialized] public bool captured;
    }

    /// <summary>
    /// One way to drive a vehicle whichever physics it uses: set the throttle, steering, brake and handbrake, read the
    /// speed. With AGES vehicle physics the inputs go to the AGES vehicle; with wheel colliders this component applies
    /// torque, brakes and steering and moves the wheel models.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Vehicle Setup/Vehicle Controller")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    public sealed class VehicleController : MonoBehaviour
    {
        public VehicleBackend backend = VehicleBackend.AgesVehicles;
        [Tooltip("The kind of vehicle this was set up as.")] public VehiclePresetKind kind = VehiclePresetKind.Pickup;
        [Tooltip("AGES vehicle physics: the vehicle to drive. Empty: found on this object.")] public AgesWheeledVehicle agesVehicle;

        [Header("Wheel colliders")]
        public List<VehicleWheelBinding> wheels = new List<VehicleWheelBinding>();
        [Min(0), Tooltip("Drive torque at each driven wheel with the throttle fully down, N·m.")] public float motorTorque = 1500f;
        [Min(0), Tooltip("Brake torque at each braked wheel, N·m.")] public float brakeTorque = 2500f;
        [Range(0, 60), Tooltip("Steering lock in degrees at low speed.")] public float maxSteer = 34f;
        [Min(1), Tooltip("Top speed in m/s; the drive fades out toward it.")] public float topSpeed = 40f;
        [Min(0), Tooltip("Steering is reduced above this speed (m/s).")] public float steerFadeSpeed = 12f;

        float _throttle, _steer, _brake, _handbrake;
        Rigidbody _body;

        public Rigidbody Body => _body != null ? _body : (_body = GetComponent<Rigidbody>());
        public float Throttle => _throttle;
        public float Steer => _steer;
        public float Brake => _brake;
        public float Handbrake => _handbrake;

        /// <summary>Speed along the vehicle's forward direction, m/s (negative in reverse).</summary>
        public float ForwardSpeed => Body != null ? Vector3.Dot(Body.linearVelocity, transform.forward) : 0f;
        public float SpeedKmh => ForwardSpeed * 3.6f;

        /// <summary>
        /// Throttle -1..1 (negative reverses: it brakes first, then backs up), steering -1..1 (positive right),
        /// brake and handbrake 0..1.
        /// </summary>
        public void SetInput(float throttle, float steer, float brake = 0f, float handbrake = 0f)
        {
            _throttle = Mathf.Clamp(throttle, -1f, 1f);
            _steer = Mathf.Clamp(steer, -1f, 1f);
            _brake = Mathf.Clamp01(brake);
            _handbrake = Mathf.Clamp01(handbrake);
        }

        public void ClearInput() => SetInput(0f, 0f, 0f, 0f);

        void Reset() => agesVehicle = GetComponent<AgesWheeledVehicle>();

        void FixedUpdate() => ApplyInput();

        /// <summary>Hands the inputs to the physics. FixedUpdate calls it; tests call it directly.</summary>
        public void ApplyInput()
        {
            if (backend == VehicleBackend.AgesVehicles)
            {
                if (agesVehicle == null) agesVehicle = GetComponent<AgesWheeledVehicle>();
                if (agesVehicle == null) return;
                // With auto-reverse, braking at a standstill selects reverse, so a negative throttle is a brake input.
                agesVehicle.Throttle = Mathf.Max(0f, _throttle);
                agesVehicle.Brake = Mathf.Clamp01(Mathf.Max(_brake, Mathf.Max(0f, -_throttle)));
                agesVehicle.Steering = _steer;
                agesVehicle.Handbrake = _handbrake;
                return;
            }

            float speed = ForwardSpeed;
            float throttle = _throttle, brake = _brake;
            // Reverse: brake while rolling forward, then drive backwards.
            if (throttle < 0f && speed > 1f) { brake = Mathf.Max(brake, -throttle); throttle = 0f; }
            else if (throttle > 0f && speed < -1f) { brake = Mathf.Max(brake, throttle); throttle = 0f; }
            float fade = Mathf.Clamp01(1f - Mathf.Abs(speed) / Mathf.Max(1f, topSpeed));
            float steerScale = 1f / (1f + Mathf.Max(0f, Mathf.Abs(speed) - steerFadeSpeed) * 0.08f);
            foreach (var w in wheels)
            {
                if (w == null || w.collider == null) continue;
                float drive = w.drive ? throttle * motorTorque * (throttle * speed >= 0f ? fade : 1f) : 0f;
                // A wheel with exactly no torque and no brake is held still at low speed; a tiny torque lets it roll when pulled.
                w.collider.motorTorque = drive != 0f ? drive : 1e-5f;
                float b = w.brake ? brake * brakeTorque : 0f;
                if (w.handbrake) b = Mathf.Max(b, _handbrake * brakeTorque * 1.5f);
                w.collider.brakeTorque = b;
                if (w.steering) w.collider.steerAngle = _steer * maxSteer * steerScale;
            }
        }

        void LateUpdate() => UpdateVisuals();

        /// <summary>Moves the wheel models to their colliders (wheel-collider backend).</summary>
        public void UpdateVisuals()
        {
            if (backend != VehicleBackend.WheelColliders) return;
            foreach (var w in wheels)
            {
                if (w == null || w.collider == null || w.visual == null) continue;
                w.collider.GetWorldPose(out var pos, out var rot);
                if (!w.captured) { w.visualRest = Quaternion.Inverse(w.collider.transform.rotation) * w.visual.rotation; w.captured = true; }
                w.visual.SetPositionAndRotation(pos, rot * w.visualRest);
            }
        }
    }
}
