// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    [Flags]
    public enum WheelFlags
    {
        None = 0,
        Steering = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_STEERING,
        Brake = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_BRAKE,
        Handbrake = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_HANDBRAKE,
        Engine = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_ENGINE,
        Abs = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_ABS,
        TractionControl = (int)AgesVehicleH.AGES_VEHICLE_WHEEL_TRACTION_CONTROL,
    }

    public enum SweepShape { Ray = AgesVehicleH.AGES_VEHICLE_SWEEP_RAY, Sphere = AgesVehicleH.AGES_VEHICLE_SWEEP_SPHERE }

    public enum TorqueCombine
    {
        None = AgesVehicleH.AGES_VEHICLE_TORQUE_COMBINE_NONE,
        Override = AgesVehicleH.AGES_VEHICLE_TORQUE_COMBINE_OVERRIDE,
        Additive = AgesVehicleH.AGES_VEHICLE_TORQUE_COMBINE_ADDITIVE,
    }

    /// <summary>One wheel type with its suspension and tyre. Geometry in metres.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Wheel Setup", fileName = "Wheel")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/WheelSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class WheelSetupAsset : VehicleSetupBase
    {
        [Header("Wheel")]
        [AgesUnit("m"), Tooltip("Tyre radius.")] public float radius = 0.32f;
        [AgesUnit("m"), Tooltip("Tyre width (gizmos and sphere traces).")] public float width = 0.2f;
        [AgesUnit("kg"), Tooltip("Spin inertia is half of mass times radius squared.")] public float mass = 20f;
        [Tooltip("What this wheel does.")] public WheelFlags flags = WheelFlags.Brake;

        [Header("Suspension")]
        [AgesUnit("m"), Tooltip("Travel above the rest position.")] public float maxRaise = 0.1f;
        [AgesUnit("m"), Tooltip("Travel below the rest position.")] public float maxDrop = 0.1f;
        [AgesUnit("N/m"), Tooltip("Spring stiffness.")] public float springRate = 25000f;
        [AgesUnit("N"), Tooltip("Kept for a later constraint suspension; not used by the force suspension.")] public float springPreload = 50f;
        [Range(0, 1), Tooltip("Damping as a fraction of critical, from spring rate and sprung mass.")] public float dampingRatio = 0.5f;
        [Range(0, 1), Tooltip("Tyre load from the spring force (1) or from the resting load (0).")] public float wheelLoadRatio = 0.5f;
        [Range(0, 1), Tooltip("Anti-roll between the two wheels of an axle.")] public float rollbarScaling = 0.15f;
        [Range(0, 10), Tooltip("Steps of length averaging for the visuals.")] public int suspensionSmoothing;
        [Tooltip("Vehicle-local direction toward the ground. Zero means straight down (-up).")] public Vector3 suspensionAxis;
        [Tooltip("Vehicle-local offset added to the point where suspension and tyre forces act, in metres.")] public Vector3 forceOffset;

        [Header("Tyre")]
        [AgesUnit("N/rad"), Tooltip("Lateral stiffness per radian of slip angle, used when no slip curve is set.")] public float corneringStiffness = 100000f;
        [Tooltip("Scales surface friction to available grip.")] public float frictionMultiplier = 2f;
        [Tooltip("Scales the friction-circle clip of the lateral force.")] public float sideSlipModifier = 1f;
        [AgesUnit("m/s"), Tooltip("Longitudinal slip speed that counts as slipping.")] public float slipThreshold = 0.2f;
        [AgesUnit("m/s"), Tooltip("Lateral speed that counts as skidding.")] public float skidThreshold = 0.2f;
        [Tooltip("Optional: slip angle in degrees (x) to lateral force in newtons (y). Replaces the stiffness.")]
        public AnimationCurve lateralSlipGraph = new AnimationCurve();

        [Header("Steering and brakes")]
        [AgesUnit("°"), Tooltip("Steering lock at full input.")] public float maxSteerAngle = 50f;
        [AgesUnit("N·m")] public float maxBrakeTorque = 1500f;
        [AgesUnit("N·m")] public float maxHandbrakeTorque = 3000f;
        [AgesUnit("rad/s"), Tooltip("Airborne wheels do not spin up past this.")] public float maxWheelspinRotation = 30f;

        [Header("Advanced")]
        [Tooltip("Ground trace shape.")] public SweepShape sweepShape = SweepShape.Ray;
        [Tooltip("How torques set from script combine with the simulated ones.")] public TorqueCombine externalTorqueCombine = TorqueCombine.None;

        /// <summary>Fills a native wheel. position and axis offsets are vehicle-local metres.</summary>
        public AgesVehicleWheelDesc Bake(Vector3 position, int axle, DescScratch scratch) => new AgesVehicleWheelDesc
        {
            position = VehicleMath.ToAges(position),
            radius = radius,
            width = width,
            mass = mass,
            suspension_axis = VehicleMath.ToAges(suspensionAxis == Vector3.zero ? Vector3.zero : suspensionAxis.normalized),
            suspension_force_offset = VehicleMath.ToAges(forceOffset),
            suspension_max_raise = maxRaise,
            suspension_max_drop = maxDrop,
            spring_rate = springRate,
            spring_preload = springPreload,
            damping_ratio = dampingRatio,
            wheel_load_ratio = wheelLoadRatio,
            rollbar_scaling = rollbarScaling,
            suspension_smoothing = (uint)Mathf.Max(0, suspensionSmoothing),
            cornering_stiffness = corneringStiffness,
            friction_multiplier = frictionMultiplier,
            side_slip_modifier = sideSlipModifier,
            slip_threshold = slipThreshold,
            skid_threshold = skidThreshold,
            max_steer_angle = maxSteerAngle,
            max_brake_torque = maxBrakeTorque,
            max_handbrake_torque = maxHandbrakeTorque,
            max_wheelspin_rotation = maxWheelspinRotation,
            flags = (uint)flags,
            axle = axle,
            sweep_shape = (int)sweepShape,
            external_torque_combine = (int)externalTorqueCombine,
            lateral_slip_graph = scratch.Curve(lateralSlipGraph),
        };
    }
}
