// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Pontoon tuning (ages_water_buoyancy). Defaults as in the header.</summary>
    [Serializable]
    public struct BuoyancySettings
    {
        [Tooltip("Switches that turn on parts of the buoyancy model, such as drag, river forces, and waves.")]
        public bool centerOnCenterOfMass, drag, riverForces, alwaysLateralPush, currentWhenFastUpstream, turnDownstream, waves, simpleWaves;
        [Min(0)] public int riverPontoon;
        [Min(0f), Tooltip("N per m^3 submerged.")] public float coefficient;
        [Min(0f)] public float damping, damping2;
        [Min(0f)] public float rampMinKmh, rampMaxKmh, rampMax;
        [Min(0f), Tooltip("Per pontoon, N.")] public float maxForce;
        [Min(0f)] public float dragCoefficient, dragCoefficient2, angularDrag, maxDragKmh;
        [Tooltip("Negative pushes towards the middle of the river.")] public float shorePush;
        [Min(0.01f)] public float riverPathWidth;
        [Min(0f)] public float maxShorePush, waterVelocityStrength, maxWaterAcceleration;
        [Range(0f, 1f)] public float downstreamStrength;
        [Min(0f)] public float downstreamStiffness, downstreamDamping, downstreamMaxAcceleration;
        [Tooltip("Direction of the downstream force in the body's local space.")]
        public Vector3 downstreamAxis;

        public static BuoyancySettings Default => new BuoyancySettings
        {
            centerOnCenterOfMass = true, riverForces = true, waves = true,
            coefficient = 1000f, damping = 1000f, damping2 = 100f,
            rampMinKmh = 20f, rampMaxKmh = 50f, rampMax = 1f, maxForce = 50000f,
            dragCoefficient = 20f, dragCoefficient2 = 0.01f, angularDrag = 1f, maxDragKmh = 15f,
            shorePush = 0.3f, riverPathWidth = 3f, maxShorePush = 3f, waterVelocityStrength = 0.01f, maxWaterAcceleration = 100f,
            downstreamStrength = 0.05f, downstreamStiffness = 20f, downstreamDamping = 5f, downstreamMaxAcceleration = 10f,
            downstreamAxis = Vector3.forward,
        };

        internal unsafe AgesWaterBuoyancy ToNative(int pontoonCount)
        {
            uint flags = 0;
            if (centerOnCenterOfMass) flags |= AgesWaterH.AGES_WATER_FLOAT_CENTER_ON_COM;
            if (drag) flags |= AgesWaterH.AGES_WATER_FLOAT_DRAG;
            if (riverForces) flags |= AgesWaterH.AGES_WATER_FLOAT_RIVER_FORCES;
            if (alwaysLateralPush) flags |= AgesWaterH.AGES_WATER_FLOAT_ALWAYS_LATERAL_PUSH;
            if (currentWhenFastUpstream) flags |= AgesWaterH.AGES_WATER_FLOAT_CURRENT_UPSTREAM;
            if (turnDownstream) flags |= AgesWaterH.AGES_WATER_FLOAT_DOWNSTREAM_TURN;
            if (waves) flags |= AgesWaterH.AGES_WATER_FLOAT_WAVES;
            if (simpleWaves) flags |= AgesWaterH.AGES_WATER_FLOAT_SIMPLE_WAVES;
            return new AgesWaterBuoyancy
            {
                size = (uint)sizeof(AgesWaterBuoyancy), version = AgesWaterH.AGES_WATER_BUOYANCY_VERSION, flags = flags,
                river_pontoon_index = (uint)Mathf.Clamp(riverPontoon, 0, Mathf.Max(pontoonCount - 1, 0)),
                buoyancy_coefficient_n_m3 = coefficient, damp_n_s_m = damping, damp2_n_s2_m2 = damping2,
                ramp_min_speed_kmh = rampMinKmh, ramp_max_speed_kmh = Mathf.Max(rampMaxKmh, rampMinKmh + 0.01f), ramp_max = rampMax,
                max_force_n = maxForce, drag_coefficient = dragCoefficient, drag_coefficient2 = dragCoefficient2,
                angular_drag_coefficient = angularDrag, max_drag_speed_kmh = maxDragKmh,
                shore_push_factor = shorePush, river_path_width_m = riverPathWidth, max_shore_push_m_s2 = maxShorePush,
                water_velocity_strength = waterVelocityStrength, max_water_accel_m_s2 = maxWaterAcceleration,
                downstream_strength = downstreamStrength, downstream_stiffness = downstreamStiffness,
                downstream_damping = downstreamDamping, downstream_max_accel = downstreamMaxAcceleration,
                downstream_axis = WaterSystem.V(downstreamAxis),
            };
        }
    }

    [CreateAssetMenu(menuName = "AGES/Water/Buoyancy Preset", fileName = "Buoyancy")]
    [Ages.EditorKit.AgesDefaultAsset("Water")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterAsset.png")]
    public sealed class AgesBuoyancyPreset : ScriptableObject
    {
        [Tooltip("Buoyancy settings that this preset applies.")]
        public BuoyancySettings settings = BuoyancySettings.Default;
        public int Version { get; private set; }
        void OnValidate() => Version++;
    }
}
