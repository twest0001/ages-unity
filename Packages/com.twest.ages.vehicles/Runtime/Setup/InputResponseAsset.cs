// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    public enum InputResponse
    {
        Linear = AgesVehicleH.AGES_VEHICLE_RESPONSE_LINEAR,
        Squared = AgesVehicleH.AGES_VEHICLE_RESPONSE_SQUARED,
        Custom = AgesVehicleH.AGES_VEHICLE_RESPONSE_CUSTOM,
    }

    [Flags]
    public enum DriveFlags
    {
        None = 0,
        ReverseAsBrake = (int)AgesVehicleH.AGES_VEHICLE_DRIVE_REVERSE_AS_BRAKE,
        ThrottleAsBrake = (int)AgesVehicleH.AGES_VEHICLE_DRIVE_THROTTLE_AS_BRAKE,
        ParkEnabled = (int)AgesVehicleH.AGES_VEHICLE_DRIVE_PARK_ENABLED,
    }

    /// <summary>How fast a smoothed input follows the raw one, and its response curve.</summary>
    [Serializable]
    public struct InputRate
    {
        [Tooltip("Input units per second, moving away from zero.")] public float rise;
        [Tooltip("Input units per second, moving back to zero.")] public float fall;
        [Tooltip("Response curve applied to the smoothed input: linear, squared or a custom curve.")]
        public InputResponse response;
        [Tooltip("Custom response: |input| 0..1 (x) to output 0..1 (y).")] public AnimationCurve custom;

        public InputRate(float rise, float fall, InputResponse response = InputResponse.Linear)
        {
            this.rise = rise;
            this.fall = fall;
            this.response = response;
            custom = new AnimationCurve();
        }

        public AgesVehicleInputRate Bake(DescScratch scratch) => new AgesVehicleInputRate
        {
            rise_rate = rise, fall_rate = fall, function = (int)response,
            custom = response == InputResponse.Custom ? scratch.Curve(custom) : default,
        };
    }

    /// <summary>Input smoothing, stop thresholds and drive options.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Input Response", fileName = "InputResponse")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/InputResponseAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class InputResponseAsset : VehicleSetupBase
    {
        public InputRate throttle = new InputRate(6, 10);
        public InputRate brake = new InputRate(6, 10);
        public InputRate steering = new InputRate(2.5f, 5, InputResponse.Squared);
        public InputRate handbrake = new InputRate(12, 12);
        public InputRate pitch = new InputRate(6, 10);
        public InputRate roll = new InputRate(6, 10);
        public InputRate yaw = new InputRate(6, 10);
        [Range(0, 1), Tooltip("Brake applied when there is no input and the vehicle is nearly stopped.")] public float idleBrakeInput;
        [AgesUnit("m/s"), Tooltip("Below this the vehicle counts as stopped.")] public float stopThreshold = 0.1f;
        [AgesUnit("m/s"), Tooltip("Travel against the selected direction that triggers braking.")] public float wrongDirectionThreshold = 1f;
        public DriveFlags flags = DriveFlags.ReverseAsBrake;

        public AgesVehicleInputDesc Bake(DescScratch scratch) => new AgesVehicleInputDesc
        {
            throttle = throttle.Bake(scratch),
            brake = brake.Bake(scratch),
            steering = steering.Bake(scratch),
            handbrake = handbrake.Bake(scratch),
            pitch = pitch.Bake(scratch),
            roll = roll.Bake(scratch),
            yaw = yaw.Bake(scratch),
            idle_brake_input = idleBrakeInput,
            stop_threshold = stopThreshold,
            wrong_direction_threshold = wrongDirectionThreshold,
            flags = (uint)flags,
        };
    }
}
