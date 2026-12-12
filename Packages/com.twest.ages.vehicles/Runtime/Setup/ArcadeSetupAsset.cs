// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    [Flags]
    public enum ArcadeFlags
    {
        None = 0,
        TorqueControl = (int)AgesVehicleH.AGES_VEHICLE_ARCADE_TORQUE_CONTROL,
        TargetRotation = (int)AgesVehicleH.AGES_VEHICLE_ARCADE_TARGET_ROTATION,
        Stabilize = (int)AgesVehicleH.AGES_VEHICLE_ARCADE_STABILIZE,
        RollVsSpeed = (int)AgesVehicleH.AGES_VEHICLE_ARCADE_ROLL_VS_SPEED,
    }

    /// <summary>Arcade assists. They act as angular or linear accelerations, so mass does not matter.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Arcade Assists", fileName = "Arcade")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/ArcadeSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class ArcadeSetupAsset : VehicleSetupBase
    {
        public ArcadeFlags flags;

        [Header("Torque control")]
        public float yawTorqueScaling;
        public float yawFromSteering;
        public float yawFromRollTorqueScaling;
        public float pitchTorqueScaling;
        public float rollTorqueScaling;
        public float rollFromSteering;
        public float torqueRotationDamping = 0.02f;

        [Header("Target rotation")]
        public float rollControlScaling;
        [AgesUnit("°")] public float rollMaxAngle;
        public float pitchControlScaling;
        [AgesUnit("°")] public float pitchMaxAngle;
        public float rotationStiffness;
        public float targetRotationDamping = 0.2f;
        public float maxAccel;
        public float autoCentreRollStrength;
        public float autoCentrePitchStrength;
        public float autoCentreYawStrength;

        [Header("Stabilize")]
        public float altitudeHold = 4f;
        public float positionHold = 8f;

        public AgesVehicleArcadeDesc Bake() => new AgesVehicleArcadeDesc
        {
            flags = (uint)flags,
            yaw_torque_scaling = yawTorqueScaling,
            yaw_from_steering = yawFromSteering,
            yaw_from_roll_torque_scaling = yawFromRollTorqueScaling,
            pitch_torque_scaling = pitchTorqueScaling,
            roll_torque_scaling = rollTorqueScaling,
            roll_from_steering = rollFromSteering,
            torque_rotation_damping = torqueRotationDamping,
            roll_control_scaling = rollControlScaling,
            roll_max_angle = rollMaxAngle,
            pitch_control_scaling = pitchControlScaling,
            pitch_max_angle = pitchMaxAngle,
            rotation_stiffness = rotationStiffness,
            target_rotation_damping = targetRotationDamping,
            max_accel = maxAccel,
            auto_centre_roll_strength = autoCentreRollStrength,
            auto_centre_pitch_strength = autoCentrePitchStrength,
            auto_centre_yaw_strength = autoCentreYawStrength,
            altitude_hold = altitudeHold,
            position_hold = positionHold,
        };
    }
}
