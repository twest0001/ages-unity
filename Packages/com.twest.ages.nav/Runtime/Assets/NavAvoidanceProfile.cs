// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Tuning for avoiding other agents and walls. Metres, seconds, m/s^2.</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Avoidance Profile", fileName = "NavAvoidanceProfile")]
    [Ages.EditorKit.AgesDefaultAsset("Navigation")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavAsset.png")]
    public sealed class NavAvoidanceProfile : ScriptableObject
    {
        [Tooltip("How far in meters an agent looks for others and walls to avoid.")]
        [Min(0f)] public float detectionDistance = 4f;

        [Header("Fades")]
        [Tooltip("Seconds at the start of a path over which avoidance fades in.")]
        [Min(0f)] public float startOfPathSeconds = 1f;
        [Tooltip("Seconds at the end of a path over which avoidance fades out.")]
        [Min(0f)] public float endOfPathSeconds = 0.5f;
        [Tooltip("Avoidance strength at the start of a path, 0 to 1.")]
        [Range(0f, 1f)] public float startOfPathScale = 0f;
        [Tooltip("Avoidance strength at the end of a path, 0 to 1.")]
        [Range(0f, 1f)] public float endOfPathScale = 0.1f;
        [Tooltip("Avoidance strength while the agent stands still, 0 to 1.")]
        [Range(0f, 1f)] public float standingScale = 0.65f;

        [Header("Separation")]
        [Tooltip("Scale on the agent's radius for the clearance kept from static obstacles.")]
        [Min(0f)] public float staticClearanceScale = 0.7f;
        [Tooltip("Scale on the agent's radius for the personal space kept around other agents.")]
        [Min(0f)] public float separationRadiusScale = 0.9f;
        [Tooltip("Acceleration in meters per second squared that pushes agents apart.")]
        [Min(0f)] public float separationAccel = 2.5f;
        [Tooltip("Distance in meters within which agents push each other apart.")]
        [Min(0f)] public float separationDistance = 0.75f;
        [Tooltip("Acceleration in meters per second squared that pushes an agent away from walls.")]
        [Min(0f)] public float wallSeparationAccel = 5f;
        [Tooltip("Distance in meters from a wall within which the wall pushes the agent away.")]
        [Min(0f)] public float wallSeparationDistance = 0.5f;
        [Tooltip("Scale on the wall push for walls behind the agent; 1 pushes as strongly as in front.")]
        [Min(0f)] public float wallBehindScale = 1f;

        [Header("Prediction")]
        [Tooltip("Seconds ahead that other agents' movement is predicted, to avoid collisions early.")]
        [Min(0f)] public float predictiveSeconds = 2.5f;
        [Tooltip("Seconds ahead that wall contact is predicted.")]
        [Min(0f)] public float wallPredictiveSeconds = 1f;
        [Tooltip("Scale on the agent's radius used when predicting collisions with other agents.")]
        [Min(0f)] public float predictiveRadiusScale = 0.65f;
        [Tooltip("Distance in meters at which a predicted collision with another agent starts to steer the agent.")]
        [Min(0f)] public float predictiveDistance = 0.75f;
        [Tooltip("Distance in meters at which a predicted wall contact starts to steer the agent.")]
        [Min(0f)] public float wallPredictiveDistance = 0.3f;
        [Tooltip("Acceleration in meters per second squared used to avoid a predicted collision with another agent.")]
        [Min(0f)] public float predictiveAccel = 7f;
        [Tooltip("Acceleration in meters per second squared used to avoid a predicted wall contact.")]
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
