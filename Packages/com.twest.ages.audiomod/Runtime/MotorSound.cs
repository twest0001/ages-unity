// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// Runs one motor model each frame and drives looping sources by its RPM.
    /// Set throttle, brake and boost from the vehicle controller.
    /// </summary>
    [AddComponentMenu("AGES/Audio Modulation/Motor Sound")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed unsafe class MotorSound : MonoBehaviour
    {
        [Serializable]
        public class Loop
        {
            [Tooltip("Looping audio source whose volume and pitch follow the engine RPM.")]
            public AudioSource source;
            [Tooltip("Volume of the loop over the engine RPM.")]
            public AnimationCurve volumeByRpm = AnimationCurve.Constant(0f, 1f, 1f);
            [Tooltip("Pitch of the loop over the engine RPM.")]
            public AnimationCurve pitchByRpm = AnimationCurve.Linear(0f, 0.7f, 1f, 1.5f);
        }

        [Tooltip("Motor model that simulates the engine, gears, and drivetrain.")]
        public MotorModel model;
        [Tooltip("Speeds come from this body; empty = from `speed`")] public Rigidbody body;
        [Tooltip("Looping sounds driven by the engine RPM.")]
        public Loop[] loops = Array.Empty<Loop>();
        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("A Control Bus, Patch or Generator that scales every loop; empty = full volume")]
        public ScriptableObject volumeModulation;

        [Range(-1f, 1f)] public float throttle;
        [Range(0f, 1f)] public float brake;
        [Tooltip("Boost amount; 0 is none. Set this from your vehicle controller.")]
        public float boost;
        [Tooltip("m/s, used without a body")] public float speed;
        [Tooltip("Friction of the surface under the vehicle; 1 is the default.")]
        public float surfaceFriction = 1f;
        [Tooltip("Friction of the motor; 1 is the default.")]
        public float motorFriction = 1f;
        [Tooltip("Whether the vehicle is driven, on the ground, able to shift gears, or has the clutch pressed.")]
        public bool driving = true, grounded = true, canShift = true, clutch;

        AgesAmMotor _motor;
        AgesAmMotorOutput _output;

        public AgesAmMotorOutput Output => _output;
        /// <summary>The event bits of this frame (AGES_AM_EVENT_*).</summary>
        public event Action<uint> MotorEvents;

        void OnEnable()
        {
            if (model == null) { Debug.LogWarning("Motor Sound has no model.", this); return; }
            _motor = model.Create();
            AudioModSystem.Handle.Closed += OnClosed;
            foreach (var loop in loops)
                if (loop.source != null) { loop.source.loop = true; loop.source.Play(); }
        }

        void OnDisable()
        {
            if (model == null) return;
            var system = AudioModSystem.Handle;
            system.Closed -= OnClosed;
            if (_motor.id != 0 && system.IsAttached) system.Api.motor_destroy(system.Context, _motor);
            _motor = default;
            foreach (var loop in loops)
                if (loop.source != null) loop.source.Stop();
        }

        void OnClosed() => _motor = default;

        void Update()
        {
            var system = AudioModSystem.Handle;
            if (_motor.id == 0 || !system.IsAttached) return;
            var local = body != null ? transform.InverseTransformDirection(body.linearVelocity)
                                     : new Vector3(0f, 0f, speed);
            var input = new AgesAmMotorInput
            {
                speed = local.magnitude, forward_speed = local.z, side_speed = Mathf.Abs(local.x), up_speed = local.y,
                throttle = throttle, brake = brake, boost = boost,
                surface_friction = surfaceFriction, motor_friction = motorFriction,
                flags = (driving ? 1u : 0u) | (grounded ? 2u : 0u) | (canShift ? 4u : 0u) | (clutch ? 8u : 0u),
            };
            var motor = _motor;
            AgesAmMotorOutput output;
            var packet = new AgesAmMotorsPacket
            {
                motors = &motor, inputs = &input, outputs = &output, dt = Time.deltaTime, count = 1,
            };
            if (system.Api.motors_update(system.Context, &packet, 0, 1) < 0) return;
            _output = output;
            float level = 1f;
            var w = world != null ? world : AudioModWorld.Active;
            if (volumeModulation != null && w != null && w.TryRead(volumeModulation, out var modulated))
                level = modulated.normalized;
            foreach (var loop in loops)
            {
                if (loop.source == null) continue;
                loop.source.volume = Mathf.Clamp01(loop.volumeByRpm.Evaluate(output.rpm) * output.volume * level);
                loop.source.pitch = loop.pitchByRpm.Evaluate(output.rpm) * output.pitch;
            }
            if (output.events != 0) MotorEvents?.Invoke(output.events);
        }
    }
}
