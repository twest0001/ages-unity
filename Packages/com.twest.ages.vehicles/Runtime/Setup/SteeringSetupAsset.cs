// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    public enum SteeringType
    {
        SingleAngle = AgesVehicleH.AGES_VEHICLE_STEER_SINGLE_ANGLE,
        AngleRatio = AgesVehicleH.AGES_VEHICLE_STEER_ANGLE_RATIO,
        Ackermann = AgesVehicleH.AGES_VEHICLE_STEER_ACKERMANN,
    }

    /// <summary>Steering geometry and how the lock reduces with speed.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Steering Setup", fileName = "Steering")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/SteeringSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class SteeringSetupAsset : VehicleSetupBase
    {
        public SteeringType type = SteeringType.AngleRatio;
        [Range(0, 1), Tooltip("Angle ratio type: the inside wheel turns by this share of the outside one.")] public float angleRatio = 0.7f;
        [Tooltip("Forward speed in m/s (x) to steering scale 0..1 (y). No keys means 1.")]
        public AnimationCurve speedCurve = DefaultSpeedCurve();

        public static AnimationCurve DefaultSpeedCurve() => new AnimationCurve(
            new Keyframe(0, 1, 0, -0.022371f), new Keyframe(8.94f, 0.8f, -0.022371f, -0.022371f),
            new Keyframe(26.82f, 0.4f, -0.022371f, -0.003729f), new Keyframe(53.64f, 0.3f, -0.003729f, 0));

        public AgesVehicleSteeringDesc Bake(DescScratch scratch) => new AgesVehicleSteeringDesc
        {
            type = (int)type, angle_ratio = angleRatio, speed_curve = scratch.Curve(speedCurve),
        };
    }
}
