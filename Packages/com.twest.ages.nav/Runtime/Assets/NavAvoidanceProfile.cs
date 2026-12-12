// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Tuning for avoiding other agents and walls. Metres, seconds, m/s^2.</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Avoidance Profile", fileName = "NavAvoidanceProfile")]
    [Ages.EditorKit.AgesDefaultAsset("Navigation")]
    public sealed class NavAvoidanceProfile : ScriptableObject
    {
        [Min(0f)] public float detectionDistance = 4f;

        [Header("Fades")]
        [Min(0f)] public float startOfPathSeconds = 1f;
        [Min(0f)] public float endOfPathSeconds = 0.5f;
        [Range(0f, 1f)] public float startOfPathScale = 0f;
        [Range(0f, 1f)] public float endOfPathScale = 0.1f;
        [Range(0f, 1f)] public float standingScale = 0.65f;

        [Header("Separation")]
        [Min(0f)] public float staticClearanceScale = 0.7f;
        [Min(0f)] public float separationRadiusScale = 0.9f;
        [Min(0f)] public float separationAccel = 2.5f;
        [Min(0f)] public float separationDistance = 0.75f;
        [Min(0f)] public float wallSeparationAccel = 5f;
        [Min(0f)] public float wallSeparationDistance = 0.5f;
        [Min(0f)] public float wallBehindScale = 1f;

        [Header("Prediction")]
        [Min(0f)] public float predictiveSeconds = 2.5f;
        [Min(0f)] public float wallPredictiveSeconds = 1f;
        [Min(0f)] public float predictiveRadiusScale = 0.65f;
        [Min(0f)] public float predictiveDistance = 0.75f;
        [Min(0f)] public float wallPredictiveDistance = 0.3f;
        [Min(0f)] public float predictiveAccel = 7f;
        [Min(0f)] public float wallPredictiveAccel = 2f;

        public unsafe AgesNavAvoidParams ToParams() => new AgesNavAvoidParams
        {
            size = (uint)sizeof(AgesNavAvoidParams),
            version = AgesNavH.AGES_NAV_STRUCT_VERSION,
            detection_distance_m = detectionDistance,
            start_of_path_s = startOfPathSeconds,
            end_of_path_s = endOfPathSeconds,
            start_of_path_scale = startOfPathScale,
            end_of_path_scale = endOfPathScale,
            standing_scale = standingScale,
            static_clearance_scale = staticClearanceScale,
            separation_radius_scale = separationRadiusScale,
            separation_accel = separationAccel,
            separation_distance_m = separationDistance,
            wall_separation_accel = wallSeparationAccel,
            wall_separation_distance_m = wallSeparationDistance,
            wall_behind_scale = wallBehindScale,
            predictive_time_s = predictiveSeconds,
            wall_predictive_time_s = wallPredictiveSeconds,
            predictive_radius_scale = predictiveRadiusScale,
            predictive_distance_m = predictiveDistance,
            wall_predictive_distance_m = wallPredictiveDistance,
            predictive_accel = predictiveAccel,
            wall_predictive_accel = wallPredictiveAccel,
        };
    }
}
