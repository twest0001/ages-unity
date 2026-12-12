// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/ChaosCloth/Source/ChaosCloth/Public/ChaosCloth/ChaosClothConfig.h (UChaosClothConfig,
//   UChaosClothSharedSimConfig), via native/systems/cloth/epic/include/ages/epic/ages_cloth_config.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>A value that a painted weight map blends: low + (high - low) * map, or low without a map.</summary>
    [Serializable]
    public struct ClothWeighted
    {
        [Tooltip("Value used where the painted weight is 0, or everywhere when no map is painted.")]
        public float low;
        [Tooltip("Value used where the painted weight is 1.")]
        public float high;

        public ClothWeighted(float low, float high)
        {
            this.low = low;
            this.high = high;
        }

        public ClothWeighted(float both) : this(both, both) { }

        public AgesClothWeighted Native => new AgesClothWeighted { low = low, high = high };
        public static ClothWeighted From(AgesClothWeighted w) => new ClothWeighted(w.low, w.high);
    }

    public enum ClothMassMode { Uniform = 0, Total = 1, Density = 2 }
    public enum ClothVelocitySpace { World = 0, Component = 1, ReferenceBone = 2 }
    public enum ClothFictitiousForces { None = 0, Legacy = 1, AppliedScale = 2, FullScale = 3 }

    /// <summary>
    /// Every cloth setting (ages_cloth_config), with the 5.9 defaults. Lengths are metres in
    /// component space, density kg/m². Assign it to an AgesCloth component or a cloth asset.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Cloth/Cloth Settings", fileName = "ClothSettings")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothSettings.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothSettings : ScriptableObject
    {
        public const int SerializationVersion = 1;
        [HideInInspector] public int serializationVersion = SerializationVersion;

        // ---- mass ----
        [Tooltip("How particle masses are set: one mass per particle, a total mass for the cloth, or a surface density.")]
        public ClothMassMode massMode = ClothMassMode.Density;
        [Min(1e-6f), Tooltip("Uniform mode: mass of every particle (kg).")]
        public float uniformMass = 0.00015f;
        [Min(1e-6f), Tooltip("Total mode: mass of the whole cloth (kg).")]
        public float totalMass = 0.5f;
        [Min(1e-4f), AgesUnit("kg/m²"), Tooltip("Density mode: mass per square meter.")]
        public float density = 0.35f;
        [Min(0), Tooltip("Lower limit of any particle's mass (kg).")]
        public float minPerParticleMass = 0.0001f;

        // ---- stiffness ----
        [Tooltip("Resistance to stretching along edges, [0, 1].")] public ClothWeighted edgeStiffness = new ClothWeighted(1);
        [Tooltip("Resistance to bending, [0, 1].")] public ClothWeighted bendingStiffness = new ClothWeighted(1);
        [Tooltip("Bend with 4-particle elements (keeps the rest angle) instead of springs across edges.")]
        public bool useBendingElements;
        [Range(0, 1), Tooltip("Bending elements: fraction of the rest angle at which the cloth starts to buckle.")]
        public float bucklingRatio;
        [Tooltip("Bending elements: stiffness once buckled, [0, 1].")] public ClothWeighted bucklingStiffness = new ClothWeighted(1);
        [Tooltip("Bending elements: 0 keeps the authored rest angle, 1 makes the rest flat.")] public ClothWeighted flatnessRatio = new ClothWeighted(0, 1);
        [Tooltip("Resistance to area change of triangles, [0, 1].")] public ClothWeighted areaStiffness = new ClothWeighted(1);
        [Range(0, 1), Tooltip("Resistance to volume change (closed meshes), [0, 1].")]
        public float volumeStiffness;
        [Tooltip("Stiffness of long-range tethers to the pinned vertices, [0, 1]. 0 turns tethers off.")]
        public ClothWeighted tetherStiffness = new ClothWeighted(1);
        [Tooltip("Multiplier on tether lengths. Above 1 lets the cloth stretch further.")]
        public ClothWeighted tetherScale = new ClothWeighted(1);
        [Tooltip("Measure tethers along the surface (geodesic) instead of straight lines.")]
        public bool useGeodesicDistance = true;
        [Range(0, 1), Tooltip("Pull towards the shape of the animation pose, [0, 1].")]
        public float shapeTargetStiffness;

        // ---- collision ----
        [Min(0), AgesUnit("m"), Tooltip("Distance the cloth keeps from collision shapes.")]
        public float collisionThickness = 0.01f;
        [Min(0), Tooltip("Friction against collision shapes.")]
        public float friction = 0.8f;
        [Tooltip("Continuous collision: stops fast shapes passing through the cloth. Costs more.")]
        public bool useCcd;
        [Tooltip("Keep the cloth from passing through itself.")]
        public bool useSelfCollisions;
        [Tooltip("Distance in meters at which cloth layers push each other apart; larger is safer but looks thicker.")]
        [Min(0), AgesUnit("m")] public float selfCollisionThickness = 0.02f;
        [Min(0), Tooltip("Friction of self-collision contacts.")] public float selfCollisionFriction;
        [Tooltip("Also push apart cloth layers that already intersect.")]
        public bool useSelfIntersections;
        [Tooltip("Self-collision with spheres at the particles (cheap, less exact).")]
        public bool useSelfCollisionSpheres;
        [Tooltip("Radius in meters of the self-collision spheres at each particle.")]
        [Min(0), AgesUnit("m")] public float selfCollisionSphereRadius = 0.005f;
        [Tooltip("How firmly self-collision spheres push apart, 0 to 1; higher is stiffer.")]
        [Range(0, 1)] public float selfCollisionSphereStiffness = 1;
        [Min(0), Tooltip("Culls sphere pairs closer than this multiple of the radius at rest.")]
        public float selfCollisionSphereRadiusCullMultiplier = 1;
        [Tooltip("Backstop radius measured from the skinned surface (older behavior).")]
        public bool useLegacyBackstop;

        // ---- damping ----
        [Range(0, 1), Tooltip("Damping of every particle's velocity.")] public float damping = 0.01f;
        [Range(0, 1), Tooltip("Damping of motion relative to the cloth's own rigid motion (reduces jitter).")]
        public float localDamping;

        // ---- aerodynamics ----
        [Tooltip("Wind acts on particles rather than on triangle faces.")]
        public bool usePointBasedWind;
        [Tooltip("Air drag, [0, 1].")] public ClothWeighted drag = new ClothWeighted(0.035f, 1);
        [Tooltip("Use separate drag for the back faces.")] public bool enableOuterDrag;
        [Tooltip("Air drag of the back faces, 0 to 1; used when separate outer drag is on.")]
        public ClothWeighted outerDrag = new ClothWeighted(0.035f, 1);
        [Tooltip("Aerodynamic lift, [0, 1].")] public ClothWeighted lift = new ClothWeighted(0.035f, 1);
        [Tooltip("Use separate lift for the back faces.")] public bool enableOuterLift;
        [Tooltip("Aerodynamic lift of the back faces, 0 to 1; used when separate outer lift is on.")]
        public ClothWeighted outerLift = new ClothWeighted(0.035f, 1);
        [Tooltip("Pressure along the normals (kg/(m·s²)); inflates a closed cloth.")]
        public ClothWeighted pressure = new ClothWeighted(0, 1);

        // ---- gravity ----
        [Tooltip("Use the gravity below instead of the scene's gravity.")]
        public bool useGravityOverride;
        [Tooltip("Multiplier on the scene's gravity.")] public float gravityScale = 1;
        [Tooltip("Gravity in meters per second squared; used when the gravity override is on.")]
        [AgesUnit("m/s²")] public Vector3 gravity = new Vector3(0, -9.80665f, 0);

        // ---- animation drive ----
        [Tooltip("Pull towards the animated position, [0, 1] per vertex.")] public ClothWeighted animDriveStiffness = new ClothWeighted(0, 1);
        [Tooltip("Damping of the anim drive.")] public ClothWeighted animDriveDamping = new ClothWeighted(0, 1);

        // ---- reference-space velocities ----
        [Tooltip("Which motion is scaled before the cloth feels it.")]
        public ClothVelocitySpace velocityScaleSpace = ClothVelocitySpace.ReferenceBone;
        [Tooltip("Share of the character's linear motion that the cloth feels, per axis of the reference space.")]
        public Vector3 linearVelocityScale = new Vector3(0.75f, 0.75f, 0.75f);
        [Tooltip("Limit the linear velocity of the reference space that the cloth feels.")]
        public bool enableLinearVelocityClamping;
        [Tooltip("Largest linear velocity in meters per second the cloth feels when clamping is on.")]
        [AgesUnit("m/s")] public Vector3 maxLinearVelocity = new Vector3(10, 10, 10);
        [Tooltip("Limit the linear acceleration of the reference space that the cloth feels.")]
        public bool enableLinearAccelerationClamping;
        [Tooltip("Largest linear acceleration in meters per second squared the cloth feels when clamping is on.")]
        [AgesUnit("m/s²")] public Vector3 maxLinearAcceleration = new Vector3(600, 600, 600);
        [Range(0, 1), Tooltip("Share of the character's turning that the cloth feels.")]
        public float angularVelocityScale = 0.75f;
        [Tooltip("Limit the angular velocity of the reference space that the cloth feels.")]
        public bool enableAngularVelocityClamping;
        [Tooltip("Largest angular velocity the cloth feels when clamping is on.")]
        public float maxAngularVelocity = 200;
        [Tooltip("Limit the angular acceleration of the reference space that the cloth feels.")]
        public bool enableAngularAccelerationClamping;
        [Tooltip("Largest angular acceleration the cloth feels when clamping is on,.")]
        public float maxAngularAcceleration = 12000;
        [Tooltip("How centrifugal and Coriolis forces from the character's rotation are applied.")]
        public ClothFictitiousForces fictitiousForces = ClothFictitiousForces.FullScale;
        [Tooltip("Scale of the fictitious angular forces.")] public float fictitiousAngularScale = 1;

        // ---- solver ----
        [Range(1, 20), Tooltip("Solver iterations per substep at 60 Hz (scaled with the frame time).")]
        public int iterationCount = 1;
        [Tooltip("Upper limit on solver iterations per substep.")]
        [Range(1, 255)] public int maxIterationCount = 10;
        [Range(1, 16), Tooltip("Substeps per frame.")] public int subdivisionCount = 1;
        [Tooltip("Simulate relative to the character (better precision far from the origin).")]
        public bool useLocalSpaceSimulation = true;
        [Tooltip("Experimental. XPBD constraints read the stiffness values as XPBD stiffness, so the default of 1 is very soft. " +
            "UE 5.9's cloth plugin does not read this setting.")]
        public bool useXpbd;
        [Min(1), AgesUnit("Hz"), Tooltip("Reference frequency for the time-dependent iteration count.")]
        public float solverFrequency = 60;
        [Min(0), AgesUnit("s"), Tooltip("If above 0, split frames into substeps no longer than this.")]
        public float dynamicSubstepDeltaTime;
        [Tooltip("Run self-collision in its own substeps instead of once per frame.")]
        public bool enableSelfCollisionSubsteps;
        [Tooltip("Number of self-collision substeps per frame when they are on; higher is more stable but slower.")]
        [Range(1, 16)] public int selfCollisionSubsteps = 1;

        /// <summary>Bumped on every edit so running instances pick the change up.</summary>
        public int Version { get; private set; }

        public void MarkChanged() => Version++;
        void OnValidate() => Version++;

        static uint B(bool b) => b ? 1u : 0u;
        static AgesVec3 V(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        static Vector3 V(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        /// <summary>Writes every setting over a config (start from config_default).</summary>
        public void Apply(ref AgesClothConfig c)
        {
            c.mass_mode = (int)massMode;
            c.uniform_mass = uniformMass;
            c.total_mass = totalMass;
            c.density = density;
            c.min_per_particle_mass = minPerParticleMass;
            c.edge_stiffness = edgeStiffness.Native;
            c.bending_stiffness = bendingStiffness.Native;
            c.use_bending_elements = B(useBendingElements);
            c.buckling_ratio = bucklingRatio;
            c.buckling_stiffness = bucklingStiffness.Native;
            c.flatness_ratio = flatnessRatio.Native;
            c.area_stiffness = areaStiffness.Native;
            c.volume_stiffness = volumeStiffness;
            c.tether_stiffness = tetherStiffness.Native;
            c.tether_scale = tetherScale.Native;
            c.use_geodesic_distance = B(useGeodesicDistance);
            c.shape_target_stiffness = shapeTargetStiffness;
            c.collision_thickness = collisionThickness;
            c.friction_coefficient = friction;
            c.use_ccd = B(useCcd);
            c.use_self_collisions = B(useSelfCollisions);
            c.self_collision_thickness = selfCollisionThickness;
            c.self_collision_friction = selfCollisionFriction;
            c.use_self_intersections = B(useSelfIntersections);
            c.use_self_collision_spheres = B(useSelfCollisionSpheres);
            c.self_collision_sphere_radius = selfCollisionSphereRadius;
            c.self_collision_sphere_stiffness = selfCollisionSphereStiffness;
            c.self_collision_sphere_radius_cull_multiplier = selfCollisionSphereRadiusCullMultiplier;
            c.use_legacy_backstop = B(useLegacyBackstop);
            c.damping_coefficient = damping;
            c.local_damping_coefficient = localDamping;
            c.use_point_based_wind_model = B(usePointBasedWind);
            c.drag = drag.Native;
            c.enable_outer_drag = B(enableOuterDrag);
            c.outer_drag = outerDrag.Native;
            c.lift = lift.Native;
            c.enable_outer_lift = B(enableOuterLift);
            c.outer_lift = outerLift.Native;
            c.pressure = pressure.Native;
            c.use_gravity_override = B(useGravityOverride);
            c.gravity_scale = gravityScale;
            c.gravity = V(gravity);
            c.anim_drive_stiffness = animDriveStiffness.Native;
            c.anim_drive_damping = animDriveDamping.Native;
            c.velocity_scale_space = (int)velocityScaleSpace;
            c.linear_velocity_scale = V(linearVelocityScale);
            c.enable_linear_velocity_clamping = B(enableLinearVelocityClamping);
            c.max_linear_velocity = V(maxLinearVelocity);
            c.enable_linear_acceleration_clamping = B(enableLinearAccelerationClamping);
            c.max_linear_acceleration = V(maxLinearAcceleration);
            c.angular_velocity_scale = angularVelocityScale;
            c.enable_angular_velocity_clamping = B(enableAngularVelocityClamping);
            c.max_angular_velocity = maxAngularVelocity;
            c.enable_angular_acceleration_clamping = B(enableAngularAccelerationClamping);
            c.max_angular_acceleration = maxAngularAcceleration;
            c.fictitious_forces_model = (int)fictitiousForces;
            c.fictitious_angular_scale = fictitiousAngularScale;
            c.iteration_count = iterationCount;
            c.max_iteration_count = Mathf.Max(iterationCount, maxIterationCount);
            c.subdivision_count = subdivisionCount;
            c.use_local_space_simulation = B(useLocalSpaceSimulation);
            c.use_xpbd_constraints = B(useXpbd);
            c.solver_frequency = solverFrequency;
            c.dynamic_substep_delta_time = dynamicSubstepDeltaTime;
            c.enable_num_self_collision_substeps = B(enableSelfCollisionSubsteps);
            c.num_self_collision_substeps = selfCollisionSubsteps;
        }

        /// <summary>Reads every setting from a config.</summary>
        public void ReadFrom(in AgesClothConfig c)
        {
            massMode = (ClothMassMode)c.mass_mode;
            uniformMass = c.uniform_mass;
            totalMass = c.total_mass;
            density = c.density;
            minPerParticleMass = c.min_per_particle_mass;
            edgeStiffness = ClothWeighted.From(c.edge_stiffness);
            bendingStiffness = ClothWeighted.From(c.bending_stiffness);
            useBendingElements = c.use_bending_elements != 0;
            bucklingRatio = c.buckling_ratio;
            bucklingStiffness = ClothWeighted.From(c.buckling_stiffness);
            flatnessRatio = ClothWeighted.From(c.flatness_ratio);
            areaStiffness = ClothWeighted.From(c.area_stiffness);
            volumeStiffness = c.volume_stiffness;
            tetherStiffness = ClothWeighted.From(c.tether_stiffness);
            tetherScale = ClothWeighted.From(c.tether_scale);
            useGeodesicDistance = c.use_geodesic_distance != 0;
            shapeTargetStiffness = c.shape_target_stiffness;
            collisionThickness = c.collision_thickness;
            friction = c.friction_coefficient;
            useCcd = c.use_ccd != 0;
            useSelfCollisions = c.use_self_collisions != 0;
            selfCollisionThickness = c.self_collision_thickness;
            selfCollisionFriction = c.self_collision_friction;
            useSelfIntersections = c.use_self_intersections != 0;
            useSelfCollisionSpheres = c.use_self_collision_spheres != 0;
            selfCollisionSphereRadius = c.self_collision_sphere_radius;
            selfCollisionSphereStiffness = c.self_collision_sphere_stiffness;
            selfCollisionSphereRadiusCullMultiplier = c.self_collision_sphere_radius_cull_multiplier;
            useLegacyBackstop = c.use_legacy_backstop != 0;
            damping = c.damping_coefficient;
            localDamping = c.local_damping_coefficient;
            usePointBasedWind = c.use_point_based_wind_model != 0;
            drag = ClothWeighted.From(c.drag);
            enableOuterDrag = c.enable_outer_drag != 0;
            outerDrag = ClothWeighted.From(c.outer_drag);
            lift = ClothWeighted.From(c.lift);
            enableOuterLift = c.enable_outer_lift != 0;
            outerLift = ClothWeighted.From(c.outer_lift);
            pressure = ClothWeighted.From(c.pressure);
            useGravityOverride = c.use_gravity_override != 0;
            gravityScale = c.gravity_scale;
            gravity = V(c.gravity);
            animDriveStiffness = ClothWeighted.From(c.anim_drive_stiffness);
            animDriveDamping = ClothWeighted.From(c.anim_drive_damping);
            velocityScaleSpace = (ClothVelocitySpace)c.velocity_scale_space;
            linearVelocityScale = V(c.linear_velocity_scale);
            enableLinearVelocityClamping = c.enable_linear_velocity_clamping != 0;
            maxLinearVelocity = V(c.max_linear_velocity);
            enableLinearAccelerationClamping = c.enable_linear_acceleration_clamping != 0;
            maxLinearAcceleration = V(c.max_linear_acceleration);
            angularVelocityScale = c.angular_velocity_scale;
            enableAngularVelocityClamping = c.enable_angular_velocity_clamping != 0;
            maxAngularVelocity = c.max_angular_velocity;
            enableAngularAccelerationClamping = c.enable_angular_acceleration_clamping != 0;
            maxAngularAcceleration = c.max_angular_acceleration;
            fictitiousForces = (ClothFictitiousForces)c.fictitious_forces_model;
            fictitiousAngularScale = c.fictitious_angular_scale;
            iterationCount = c.iteration_count;
            maxIterationCount = c.max_iteration_count;
            subdivisionCount = c.subdivision_count;
            useLocalSpaceSimulation = c.use_local_space_simulation != 0;
            useXpbd = c.use_xpbd_constraints != 0;
            solverFrequency = c.solver_frequency;
            dynamicSubstepDeltaTime = c.dynamic_substep_delta_time;
            enableSelfCollisionSubsteps = c.enable_num_self_collision_substeps != 0;
            selfCollisionSubsteps = c.num_self_collision_substeps;
            Version++;
        }
    }
}
