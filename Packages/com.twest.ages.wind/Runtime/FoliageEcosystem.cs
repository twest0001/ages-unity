// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>One plant of an ecosystem (ages_wind_foliage_type). Metres, degrees, simulation years.</summary>
    [Serializable]
    public class FoliageType
    {
        [Tooltip("Wind species this plant uses for its look and wind motion.")]
        public WindSpecies species;
        [Tooltip("Material used to draw the plant.")]
        public Material material;

        [Header("Space")]
        [Min(0)] public float collisionRadius = 1f;
        [Min(0)] public float shadeRadius = 1f;
        [Tooltip("Whether the plant can keep growing when it is in the shade of other plants.")]
        public bool canGrowInShade;
        [Tooltip("Whether the plant can start from a seed in the shade of other plants.")]
        public bool spawnsInShade;

        [Header("Seeding")]
        [Tooltip("Squared: seeds per 10 m x 10 m.")]
        [Min(0)] public float seedDensity = 1f;
        [Min(0)] public float maxInitialSeedOffset;
        [Min(0)] public float averageSpreadDistance = 0.5f;
        [Min(0)] public float spreadVariance = 1.5f;
        [Min(0)] public int seedsPerStep = 3;
        [Min(0)] public int steps = 3;
        [Tooltip("Random seed; the same seed gives the same growth.")]
        public int seed;

        [Header("Growth")]
        [Min(0)] public float maxInitialAge;
        [Min(0)] public float maxAge = 10f;
        [Tooltip("Priority when plants overlap; the plant with the higher value wins.")]
        public float overlapPriority;
        [Tooltip("Smallest scale a plant can grow to.")]
        public float scaleMin = 1f;
        [Tooltip("Largest scale a plant can grow to.")]
        public float scaleMax = 3f;
        [Tooltip("Scale as a share of the maximum over the plant's age, from young on the left to old on the right.")]
        public AnimationCurve scaleByAge = AnimationCurve.Linear(0, 0, 1, 1);
        [Tooltip("Density of this plant over distance from the center, from near on the left to far on the right.")]
        public AnimationCurve densityByDistance = AnimationCurve.Linear(0, 1, 1, 0);

        [Header("Placement")]
        [Tooltip("Tilt the plant to match the surface normal.")]
        public bool alignToNormal = true;
        [Range(0, 90)] public float alignMaxAngle;
        [Tooltip("Give each plant a random rotation around its up axis.")]
        public bool randomYaw = true;
        [Range(0, 45)] public float randomPitch;
        [Range(0, 90)] public float slopeMin;
        [Range(0, 90)] public float slopeMax = 45f;
        [Tooltip("Lowest height in meters where the plant can grow.")]
        public float heightMin = -2621.44f;
        [Tooltip("Highest height in meters where the plant can grow.")]
        public float heightMax = 2621.44f;
        [Tooltip("Smallest vertical offset in meters from the ground.")]
        public float zOffsetMin;
        [Tooltip("Largest vertical offset in meters from the ground.")]
        public float zOffsetMax;

        static unsafe AgesWindCurve ToCurve(AnimationCurve curve)
        {
            AgesWindCurve result = default;
            result.count = AgesWindH.AGES_WIND_CURVE_POINTS;
            for (int i = 0; i < 8; i++)
            {
                float x = i / 7f;
                result.x[i] = x;
                result.y[i] = curve.Evaluate(x);
            }
            return result;
        }

        internal unsafe AgesWindFoliageType ToNative()
        {
            uint flags = (canGrowInShade ? AgesWindH.AGES_WIND_FOLIAGE_CAN_GROW_IN_SHADE : 0u) |
                         (spawnsInShade ? AgesWindH.AGES_WIND_FOLIAGE_SPAWNS_IN_SHADE : 0u) |
                         (alignToNormal ? AgesWindH.AGES_WIND_FOLIAGE_ALIGN_TO_NORMAL : 0u) |
                         (randomYaw ? AgesWindH.AGES_WIND_FOLIAGE_RANDOM_YAW : 0u);
            return new AgesWindFoliageType
            {
                size = (uint)sizeof(AgesWindFoliageType),
                version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                collision_radius = collisionRadius,
                shade_radius = shadeRadius,
                average_spread_distance = averageSpreadDistance,
                spread_variance = spreadVariance,
                max_initial_seed_offset = maxInitialSeedOffset,
                initial_seed_density = seedDensity,
                max_initial_age = maxInitialAge,
                max_age = maxAge,
                overlap_priority = overlapPriority,
                scale_min = scaleMin,
                scale_max = scaleMax,
                num_steps = steps,
                seeds_per_step = seedsPerStep,
                distribution_seed = seed,
                flags = flags,
                align_max_angle_rad = alignMaxAngle * Mathf.Deg2Rad,
                random_pitch_rad = randomPitch * Mathf.Deg2Rad,
                slope_min_rad = slopeMin * Mathf.Deg2Rad,
                slope_max_rad = slopeMax * Mathf.Deg2Rad,
                height_min = heightMin,
                height_max = heightMax,
                z_offset_min = zOffsetMin,
                z_offset_max = zOffsetMax,
                scale_curve = ToCurve(scaleByAge),
                falloff_curve = ToCurve(densityByDistance),
            };
        }
    }

    [CreateAssetMenu(menuName = "AGES/Wind/Foliage Ecosystem", fileName = "FoliageEcosystem")]
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindAsset.png")]
    public class FoliageEcosystem : ScriptableObject
    {
        public FoliageType[] types = { new FoliageType() };
    }
}
