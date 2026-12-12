// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Hair
{
    /// <summary>Simulation parameters of a groom. Defaults match ages_hair's default_params.</summary>
    [CreateAssetMenu(menuName = "AGES/Hair/Physics", fileName = "HairPhysics")]
    [Ages.EditorKit.AgesDefaultAsset("Hair")]
    [UnityEngine.Icon("Packages/com.twest.ages.hair/Editor/Icons/AgesHairAsset.png")]
    public sealed class AgesHairPhysics : ScriptableObject
    {
        [Tooltip("Off: strands follow the skinned rest shape.")]
        public bool simulate = true;
        [Range(30, 1000)] public int stepsPerSecond = 120;
        [Range(1, 16)] public int maxStepsPerFrame = 8;
        [Range(1, 64)] public int iterations = 5;

        [Header("External forces")]
        [Tooltip("Gravity acceleration in meters per second squared.")]
        public Vector3 gravity = new Vector3(0f, -9.81f, 0f);
        [Range(0f, 1f)] public float airDrag = 0.1f;
        [Tooltip("Air velocity in meters per second; strands are pushed toward it.")]
        public Vector3 airVelocity;
        [Range(0f, 1f)] public float linearVelocityScale = 1f;
        [Range(0f, 1f)] public float angularVelocityScale = 1f;
        [Min(0f)] public float teleportDistance = 0.5f;

        [Header("Strands")]
        [Min(0.000001f)] public float stretchStiffnessGpa = 1f;
        [Min(0f)] public float bendStiffnessGpa = 0.01f;
        [Range(0f, 1f)] public float stretchDamping = 0.005f;
        [Range(0f, 1f)] public float bendDamping = 0.005f;
        [Range(0.001f, 10f)] public float thicknessMm = 0.1f;
        [Range(0.01f, 100f)] public float densityGcm3 = 1f;

        [Header("Collision")]
        [Min(0f)] public float collisionRadiusMm = 1f;
        [Range(0f, 1f)] public float staticFriction = 0.1f;
        [Range(0f, 1f)] public float kineticFriction = 0.1f;

        [Header("Along the strand, root to tip")]
        [Tooltip("Bend stiffness multiplier from root (left) to tip (right); lower is floppier.")]
        public AnimationCurve bendScale = AnimationCurve.Constant(0f, 1f, 1f);
        [Tooltip("Stretch stiffness multiplier from root (left) to tip (right); lower stretches more.")]
        public AnimationCurve stretchScale = AnimationCurve.Constant(0f, 1f, 1f);
        [Tooltip("Collision radius multiplier from root (left) to tip (right).")]
        public AnimationCurve radiusScale = AnimationCurve.Linear(0f, 1f, 1f, 0.1f);
        [Tooltip("Strand thickness multiplier from root (left) to tip (right).")]
        public AnimationCurve thicknessScale = AnimationCurve.Constant(0f, 1f, 1f);

        /// <summary>Overwrites the mapped fields of a block filled by the library.</summary>
        public unsafe void Apply(ref AgesHairParams p)
        {
            p.solver = simulate ? AgesHairH.AGES_HAIR_SOLVER_SPRINGS : AgesHairH.AGES_HAIR_SOLVER_NONE;
            p.steps_per_second = (uint)stepsPerSecond;
            p.max_steps_per_frame = (uint)maxStepsPerFrame;
            p.iterations = (uint)iterations;
            for (int i = 0; i < 3; i++)
            {
                p.gravity_m_s2[i] = gravity[i];
                p.air_velocity_m_s[i] = airVelocity[i];
            }
            p.air_drag = airDrag;
            p.linear_velocity_scale = linearVelocityScale;
            p.angular_velocity_scale = angularVelocityScale;
            p.teleport_distance_m = teleportDistance;
            p.stretch_stiffness_gpa = stretchStiffnessGpa;
            p.bend_stiffness_gpa = bendStiffnessGpa;
            p.stretch_damping = stretchDamping;
            p.bend_damping = bendDamping;
            p.thickness_mm = thicknessMm;
            p.density_g_cm3 = densityGcm3;
            p.collision_radius_mm = collisionRadiusMm;
            p.static_friction = staticFriction;
            p.kinetic_friction = kineticFriction;
            int samples = (int)AgesHairH.AGES_HAIR_CURVE_SAMPLES;
            for (int i = 0; i < samples; i++)
            {
                float u = i / (float)(samples - 1);
                p.bend_scale[i] = bendScale.Evaluate(u);
                p.stretch_scale[i] = stretchScale.Evaluate(u);
                p.radius_scale[i] = radiusScale.Evaluate(u);
                p.thickness_scale[i] = thicknessScale.Evaluate(u);
            }
        }
    }
}
