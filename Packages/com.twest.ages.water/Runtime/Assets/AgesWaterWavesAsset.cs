// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>A Gerstner wave set: generated from a seed, or listed wave by wave.</summary>
    [CreateAssetMenu(menuName = "AGES/Water/Wave Set", fileName = "Waves")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterAsset.png")]
    public sealed class AgesWaterWavesAsset : ScriptableObject
    {
        [Serializable]
        public struct Wave
        {
            [Tooltip("Degrees from world forward (+Z) towards right (+X).")] public float directionDegrees;
            [Min(0.001f)] public float wavelength;
            [Min(0f)] public float amplitude;
            [Range(0f, 1f)] public float steepness;
        }

        [Tooltip("Use the waves listed below instead of generating them.")]
        public bool useExplicitWaves;
        [Tooltip("Waves used when explicit waves are on.")]
        public Wave[] waves = Array.Empty<Wave>();

        [Header("Generator")]
        [Range(1, 128)] public int count = 16;
        [Tooltip("Random seed; the same seed gives the same generated waves.")]
        public int seed;
        [Min(0f)] public float randomness;
        [Min(0.001f)] public float minWavelength = 5.21f;
        [Min(0.001f)] public float maxWavelength = 60f;
        [Min(0f)] public float wavelengthFalloff = 2f;
        [Min(0f)] public float minAmplitude = 0.04f;
        [Min(0f)] public float maxAmplitude = 0.8f;
        [Min(0f)] public float amplitudeFalloff = 2f;
        [Tooltip("Direction of the wind in degrees; generated waves lean toward it.")]
        public float windDegrees;
        [Min(0f)] public float directionSpreadDegrees = 1325f;
        [Range(0f, 1f)] public float smallSteepness = 0.4f;
        [Range(0f, 1f)] public float largeSteepness = 0.2f;
        [Min(0f)] public float steepnessFalloff = 1f;

        /// <summary>Raised when the asset is edited.</summary>
        public int Version { get; private set; }

        void OnValidate() => Version++;

        internal unsafe int Create(ref AgesWaterApi api, void* ctx, AgesWaterWaves* outSet)
        {
            if (useExplicitWaves)
            {
                int n = Mathf.Clamp(waves.Length, 0, (int)AgesWaterH.AGES_WATER_MAX_WAVES);
                var native = stackalloc AgesWaterWave[Mathf.Max(n, 1)];
                for (int i = 0; i < n; ++i)
                {
                    float a = waves[i].directionDegrees * Mathf.Deg2Rad;
                    native[i] = new AgesWaterWave
                    {
                        dir_x = Mathf.Cos(a), dir_y = Mathf.Sin(a),
                        wavelength_m = waves[i].wavelength, amplitude_m = waves[i].amplitude, steepness = waves[i].steepness,
                    };
                }
                return api.waves_create_explicit(ctx, native, (uint)n, outSet);
            }
            var gen = new AgesWaterWaveGen
            {
                size = (uint)sizeof(AgesWaterWaveGen), version = AgesWaterH.AGES_WATER_WAVE_GEN_VERSION,
                num_waves = (uint)count, seed = seed, randomness = randomness,
                min_wavelength_m = minWavelength, max_wavelength_m = Mathf.Max(minWavelength, maxWavelength),
                wavelength_falloff = wavelengthFalloff,
                min_amplitude_m = minAmplitude, max_amplitude_m = Mathf.Max(minAmplitude, maxAmplitude),
                amplitude_falloff = amplitudeFalloff,
                wind_angle_rad = windDegrees * Mathf.Deg2Rad, direction_spread_rad = directionSpreadDegrees * Mathf.Deg2Rad,
                small_steepness = smallSteepness, large_steepness = largeSteepness, steepness_falloff = steepnessFalloff,
            };
            return api.waves_create_generated(ctx, &gen, outSet);
        }
    }
}
