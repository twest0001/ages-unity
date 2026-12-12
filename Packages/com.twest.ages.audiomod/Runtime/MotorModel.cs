// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    public enum MotorComponentKind
    {
        ThrottleState, Boost, Reverse, Resistance, RpmCurve, Physics, RevLimiter, VelocitySync
    }

    [Flags]
    public enum MotorComponentFlags : uint
    {
        Enabled = 0x1,
        BoostScaleByStrength = 0x2,
        BoostModifyPitch = 0x4,
        InfiniteGears = 0x8,
        DownshiftToZero = 0x10,
        LimitShiftToZero = 0x20,
        LimitOnClutch = 0x40,
        LimitOnReverse = 0x80,
        LimitHoldRpmInReverse = 0x100,
    }

    /// <summary>The components of a motor sound simulation. Speeds are m/s unless named km/h.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Motor Model", fileName = "MotorModel")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class MotorModel : ScriptableObject
    {
        [Serializable]
        public class Gear
        {
            [Tooltip("Gear ratio; higher means the engine turns faster for the same speed.")]
            public float ratio = 1f;
            [Tooltip("RPM curve: the gear ends at this speed")] public float speedTopKmh = 50f;
            [Tooltip("RPM over the speed ratio inside the gear")]
            public AnimationCurve rpm = AnimationCurve.Linear(0f, 0.2f, 1f, 1f);
        }

        [Serializable]
        public class Part
        {
            [Tooltip("What this part simulates, such as throttle, boost, or gearbox.")]
            public MotorComponentKind kind;
            [Tooltip("Switches that change how this part behaves, such as whether it is enabled.")]
            public MotorComponentFlags flags = MotorComponentFlags.Enabled;
            [Tooltip("Order in which parts are updated; lower values run first.")]
            public int sortOrder;
            [Tooltip("AGES_AM_P_* of the kind")] public float[] parameters = Array.Empty<float>();
            [Tooltip("Boost: pitch over boost. Resistance: friction over side speed. Velocity sync: RPM over speed.")]
            public AnimationCurve curve = new AnimationCurve();
            [Tooltip("RPM curve and physics")] public List<Gear> gears = new List<Gear>();
        }

        [Tooltip("Parts that make up the motor simulation, run in sort order.")]
        public List<Part> parts = new List<Part>();

        /// <summary>The 5.9 defaults, with speeds in m/s.</summary>
        public static float[] Defaults(MotorComponentKind kind)
        {
            switch (kind)
            {
                case MotorComponentKind.ThrottleState: return new[] { 1f };
                case MotorComponentKind.Boost: return new[] { 5f, 4f, 2f, 1f };
                case MotorComponentKind.Reverse: return new[] { 1f };
                case MotorComponentKind.Resistance: return new[] { 1f, 1f };
                case MotorComponentKind.RpmCurve: return new[] { 0f };
                case MotorComponentKind.Physics:
                    return new[] { 900f, 2500f, 6000f, 10f, 0.9f, 0.97f, 0.94f, 1f, 1f, 50f, 0.66f, 1f, 0.015f, 0f };
                case MotorComponentKind.RevLimiter: return new float[7];
                default: return new[] { 0.1f, 0.1f, 2f, 3f, 0.5f };
            }
        }

        void OnValidate()
        {
            foreach (var part in parts)
            {
                var defaults = Defaults(part.kind);
                if (part.parameters != null && part.parameters.Length == defaults.Length) continue;
                part.parameters = defaults;
                if (part.kind == MotorComponentKind.Boost) part.flags |= MotorComponentFlags.BoostModifyPitch;
            }
        }

        static void AddCurve(AnimationCurve curve, List<AgesAmCurveKey> keys, out uint first, out uint count)
        {
            first = (uint)keys.Count;
            count = 0;
            if (curve == null || curve.length == 0) return;
            float from = curve[0].time, to = curve[curve.length - 1].time;
            int samples = curve.length == 1 ? 1 : 32;
            for (int i = 0; i < samples; i++)
            {
                float x = samples == 1 ? from : Mathf.Lerp(from, to, i / (float)(samples - 1));
                keys.Add(new AgesAmCurveKey { time = x, value = curve.Evaluate(x) });
            }
            count = (uint)samples;
        }

        /// <summary>Create a native motor from this asset. The caller destroys it.</summary>
        public unsafe AgesAmMotor Create()
        {
            var components = new AgesAmMotorComponent[parts.Count];
            var gears = new List<AgesAmGear>();
            var keys = new List<AgesAmCurveKey>();
            for (int i = 0; i < parts.Count; i++)
            {
                var part = parts[i];
                var c = new AgesAmMotorComponent
                {
                    kind = (int)part.kind, flags = (uint)part.flags, sort_order = part.sortOrder,
                    first_gear = (uint)gears.Count, gear_count = (uint)part.gears.Count,
                };
                AddCurve(part.curve, keys, out c.first_key, out c.key_count);
                var values = part.parameters ?? Array.Empty<float>();
                for (int p = 0; p < values.Length && p < 16; p++) c.p[p] = values[p];
                foreach (var gear in part.gears)
                {
                    var g = new AgesAmGear { ratio = gear.ratio, speed_top = gear.speedTopKmh };
                    AddCurve(gear.rpm, keys, out g.first_key, out g.key_count);
                    gears.Add(g);
                }
                components[i] = c;
            }
            var system = AudioModSystem.Open();
            var gearArray = gears.ToArray();
            var keyArray = keys.ToArray();
            AgesAmMotor motor;
            fixed (AgesAmMotorComponent* componentPointer = components)
            fixed (AgesAmGear* gearPointer = gearArray)
            fixed (AgesAmCurveKey* keyPointer = keyArray)
            {
                var desc = new AgesAmMotorDesc
                {
                    size = (uint)sizeof(AgesAmMotorDesc), version = 1,
                    components = componentPointer, gears = gearPointer, curve_keys = keyPointer,
                    component_count = (uint)components.Length, gear_count = (uint)gearArray.Length,
                    curve_key_count = (uint)keyArray.Length,
                };
                AgesCore.Check(system.Api.motor_create(system.Context, &desc, &motor), $"motor_create({name})");
            }
            return motor;
        }
    }
}
