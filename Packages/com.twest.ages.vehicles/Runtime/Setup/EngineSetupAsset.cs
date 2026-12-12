// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>Engine: torque curve and rev behaviour.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Engine Setup", fileName = "Engine")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/EngineSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class EngineSetupAsset : VehicleSetupBase
    {
        [AgesUnit("N·m"), Tooltip("Torque at the curve's peak.")] public float maxTorque = 300f;
        [AgesUnit("rpm")] public float maxRpm = 4500f;
        [AgesUnit("rpm")] public float idleRpm = 1200f;
        [AgesUnit("N·m/rpm"), Tooltip("Engine braking per RPM with the throttle released.")] public float brakeEffect = 0.05f;
        [AgesUnit("kg·m²"), Tooltip("How fast the engine revs up out of gear.")] public float revUpMoi = 5f;
        [AgesUnit("rpm/s"), Tooltip("How fast it revs down out of gear.")] public float revDownRate = 600f;

        [Tooltip("RPM (x) to torque (y). Only the shape matters: its peak is scaled to Max torque. No keys means no engine.")]
        public AnimationCurve torqueCurve = DefaultTorqueCurve();

        public static AnimationCurve DefaultTorqueCurve() => Linear(
            new Keyframe(0, 180), new Keyframe(1200, 240), new Keyframe(2500, 300), new Keyframe(3500, 285), new Keyframe(4500, 225));

        static AnimationCurve Linear(params Keyframe[] keys)
        {
            for (int i = 0; i < keys.Length; i++)
            {
                if (i > 0) keys[i].inTangent = (keys[i].value - keys[i - 1].value) / (keys[i].time - keys[i - 1].time);
                if (i < keys.Length - 1) keys[i].outTangent = (keys[i + 1].value - keys[i].value) / (keys[i + 1].time - keys[i].time);
            }
            return new AnimationCurve(keys);
        }

        public AgesVehicleEngineDesc Bake(DescScratch scratch) => new AgesVehicleEngineDesc
        {
            max_torque = maxTorque,
            max_rpm = maxRpm,
            idle_rpm = idleRpm,
            brake_effect = brakeEffect,
            rev_up_moi = revUpMoi,
            rev_down_rate = revDownRate,
            torque_curve = scratch.Curve(torqueCurve),
        };

        /// <summary>Torque in N·m at an RPM, as the library scales the curve.</summary>
        public float TorqueAt(float rpm)
        {
            if (torqueCurve == null || torqueCurve.length == 0) return 0;
            float peak = 0;
            float lo = torqueCurve[0].time, hi = torqueCurve[torqueCurve.length - 1].time;
            for (int i = 0; i < 64; i++) peak = Mathf.Max(peak, torqueCurve.Evaluate(Mathf.Lerp(lo, hi, i / 63f)));
            return peak <= 0 ? 0 : maxTorque * Mathf.Max(0, torqueCurve.Evaluate(Mathf.Clamp(rpm, lo, hi))) / peak;
        }
    }
}
