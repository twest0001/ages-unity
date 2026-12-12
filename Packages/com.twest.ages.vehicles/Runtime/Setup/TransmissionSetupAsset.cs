// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    public enum TransmissionType { Manual = AgesVehicleH.AGES_VEHICLE_TRANSMISSION_MANUAL, Automatic = AgesVehicleH.AGES_VEHICLE_TRANSMISSION_AUTOMATIC }

    /// <summary>Gearbox: ratios, shift points and efficiency.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Transmission Setup", fileName = "Transmission")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/TransmissionSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class TransmissionSetupAsset : VehicleSetupBase
    {
        public TransmissionType type = TransmissionType.Automatic;
        [Tooltip("Braking at a standstill selects reverse.")] public bool autoReverse = true;
        [Tooltip("Gear 1 first.")] public float[] forwardRatios = { 2.85f, 2.02f, 1.35f, 1.0f };
        [Tooltip("Positive numbers; the library applies the sign.")] public float[] reverseRatios = { 2.86f };
        public float finalDriveRatio = 3.08f;
        [AgesUnit("rpm"), Tooltip("Automatic: shift up above this.")] public float changeUpRpm = 4000f;
        [AgesUnit("rpm"), Tooltip("Automatic: shift down below this.")] public float changeDownRpm = 2000f;
        [AgesUnit("s"), Tooltip("Time in neutral during a shift.")] public float gearChangeTime = 0.4f;
        [Range(0, 1), Tooltip("Share of engine torque that reaches the wheels.")] public float efficiency = 0.9f;

        public unsafe AgesVehicleTransmissionDesc Bake()
        {
            var d = new AgesVehicleTransmissionDesc
            {
                type = (int)type,
                flags = autoReverse ? AgesVehicleH.AGES_VEHICLE_TRANSMISSION_AUTO_REVERSE : 0,
                final_drive_ratio = finalDriveRatio,
                change_up_rpm = changeUpRpm,
                change_down_rpm = changeDownRpm,
                gear_change_time = gearChangeTime,
                efficiency = efficiency,
            };
            d.forward_gear_count = (uint)Mathf.Min(forwardRatios?.Length ?? 0, (int)AgesVehicleH.AGES_VEHICLE_MAX_FORWARD_GEARS);
            d.reverse_gear_count = (uint)Mathf.Min(reverseRatios?.Length ?? 0, (int)AgesVehicleH.AGES_VEHICLE_MAX_REVERSE_GEARS);
            for (int i = 0; i < d.forward_gear_count; i++) d.forward_ratios[i] = forwardRatios[i];
            for (int i = 0; i < d.reverse_gear_count; i++) d.reverse_ratios[i] = reverseRatios[i];
            return d;
        }
    }
}
