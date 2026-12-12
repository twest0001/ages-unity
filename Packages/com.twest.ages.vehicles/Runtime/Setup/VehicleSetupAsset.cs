// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    public enum Differential
    {
        FromWheelFlags = AgesVehicleH.AGES_VEHICLE_DIFF_UNDEFINED,
        AllWheelDrive = AgesVehicleH.AGES_VEHICLE_DIFF_AWD,
        FrontWheelDrive = AgesVehicleH.AGES_VEHICLE_DIFF_FWD,
        RearWheelDrive = AgesVehicleH.AGES_VEHICLE_DIFF_RWD,
    }

    [Flags]
    public enum VehicleFlags
    {
        None = 0,
        DisableSuspension = (int)AgesVehicleH.AGES_VEHICLE_DISABLE_SUSPENSION,
        DisableWheelFriction = (int)AgesVehicleH.AGES_VEHICLE_DISABLE_WHEEL_FRICTION,
        DisableMechanical = (int)AgesVehicleH.AGES_VEHICLE_DISABLE_MECHANICAL,
        DisableSleep = (int)AgesVehicleH.AGES_VEHICLE_DISABLE_SLEEP,
        LegacyFrictionPoint = (int)AgesVehicleH.AGES_VEHICLE_LEGACY_FRICTION_POINT,
    }

    public enum ControlSurface
    {
        Fixed = AgesVehicleH.AGES_VEHICLE_AEROFOIL_FIXED,
        Wing = AgesVehicleH.AGES_VEHICLE_AEROFOIL_WING,
        Rudder = AgesVehicleH.AGES_VEHICLE_AEROFOIL_RUDDER,
        Elevator = AgesVehicleH.AGES_VEHICLE_AEROFOIL_ELEVATOR,
    }

    public enum ThrusterType
    {
        Fixed = AgesVehicleH.AGES_VEHICLE_THRUSTER_FIXED,
        Wing = AgesVehicleH.AGES_VEHICLE_THRUSTER_WING,
        Rudder = AgesVehicleH.AGES_VEHICLE_THRUSTER_RUDDER,
        Elevator = AgesVehicleH.AGES_VEHICLE_THRUSTER_ELEVATOR,
        HelicopterRotor = AgesVehicleH.AGES_VEHICLE_THRUSTER_HELICOPTER_ROTOR,
    }

    /// <summary>A wing, rudder or elevator. Offsets and axes are vehicle-local.</summary>
    [Serializable]
    public struct AerofoilSetup
    {
        [Tooltip("What the surface does: fixed, or a wing, rudder or elevator that deflects with input.")]
        public ControlSurface type;
        [Tooltip("Position from the vehicle origin, meters.")] public Vector3 offset;
        [Tooltip("Lift direction. Zero means up.")] public Vector3 upAxis;
        [Tooltip("Surface area in square meters; larger makes more lift and drag.")]
        [AgesUnit("m²")] public float area;
        [Tooltip("Camber of the surface in degrees; adds lift at zero angle of attack.")]
        [AgesUnit("°")] public float camber;
        [AgesUnit("°"), Tooltip("Deflection at full input.")] public float maxControlAngle;
        [Tooltip("Angle of attack in degrees at which the surface stalls and loses lift.")]
        [AgesUnit("°")] public float stallAngle;
        [Tooltip("Multiplier on the lift; 1 is unchanged.")]
        public float liftMultiplier;
        [Tooltip("Multiplier on the drag; 1 is unchanged.")]
        public float dragMultiplier;

        public static AerofoilSetup Default => new AerofoilSetup
        {
            area = 1, camber = 3, stallAngle = 16, liftMultiplier = 1, dragMultiplier = 1,
        };

        public AgesVehicleAerofoilDesc Bake() => new AgesVehicleAerofoilDesc
        {
            offset = VehicleMath.ToAges(offset),
            up_axis = VehicleMath.ToAges(upAxis == Vector3.zero ? Vector3.up : upAxis.normalized),
            area = area, camber = camber, type = (int)type, max_control_angle = maxControlAngle,
            stall_angle = stallAngle, lift_multiplier = liftMultiplier, drag_multiplier = dragMultiplier,
        };
    }

    /// <summary>A thruster or rotor. Offsets are from the centre of mass.</summary>
    [Serializable]
    public struct ThrusterSetup
    {
        [Tooltip("What the thruster does: fixed, or a wing, rudder, elevator or helicopter rotor.")]
        public ThrusterType type;
        [Tooltip("Position from the center of mass, meters.")] public Vector3 offset;
        [Tooltip("Thrust direction. Zero means forward.")] public Vector3 axis;
        [AgesUnit("N"), Tooltip("Force at full throttle.")] public float maxThrustForce;
        [Tooltip("Largest deflection in degrees of the thrust direction at full control input.")]
        [AgesUnit("°")] public float maxControlAngle;

        public AgesVehicleThrusterDesc Bake() => new AgesVehicleThrusterDesc
        {
            offset = VehicleMath.ToAges(offset),
            axis = VehicleMath.ToAges(axis == Vector3.zero ? Vector3.forward : axis.normalized),
            max_thrust_force = maxThrustForce, type = (int)type, max_control_angle = maxControlAngle,
        };
    }

    /// <summary>The whole vehicle setup: chassis aerodynamics, drivetrain and the part assets.</summary>
    [CreateAssetMenu(menuName = "AGES/Vehicles/Vehicle Setup", fileName = "Vehicle")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/VehicleSetupAsset.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    public sealed class VehicleSetupAsset : VehicleSetupBase
    {
        [Header("Parts")]
        [Tooltip("No engine asset means no engine.")] public EngineSetupAsset engine;
        [Tooltip("Optional; the defaults are an automatic 4-speed.")] public TransmissionSetupAsset transmission;
        [Tooltip("Optional.")] public SteeringSetupAsset steering;
        [Tooltip("Optional; no asset means every assist is off.")] public ArcadeSetupAsset arcade;
        [Tooltip("Optional.")] public InputResponseAsset input;

        [Header("Drivetrain")]
        public Differential differential = Differential.RearWheelDrive;
        [Range(0, 1), Tooltip("All wheel drive: 0 = all front, 1 = all rear.")] public float frontRearSplit = 0.5f;

        [Header("Aerodynamics")]
        public float dragCoefficient = 0.3f;
        public float downforceCoefficient = 0.3f;
        [AgesUnit("m²"), Tooltip("Frontal area.")] public float dragArea = 2.52f;
        public List<AerofoilSetup> aerofoils = new List<AerofoilSetup>();
        public List<ThrusterSetup> thrusters = new List<ThrusterSetup>();

        [Header("Sleeping")]
        [AgesUnit("m/s"), Tooltip("A grounded, idle vehicle may sleep below this speed.")] public float sleepThreshold = 0.1f;
        [Range(0, 1), Tooltip("Cosine of the steepest slope it may sleep on.")] public float sleepSlopeLimit = 0.866f;

        [Header("Advanced")]
        public VehicleFlags flags;

        public bool References(VehicleSetupBase part) =>
            part == this || part == engine || part == transmission || part == steering || part == arcade || part == input;

        /// <summary>Fills a native vehicle description; wheels come from the components.</summary>
        public unsafe AgesVehicleDesc Bake(AgesVehicleWheelDesc* wheels, int wheelCount, DescScratch scratch)
        {
            var d = new AgesVehicleDesc
            {
                size = (uint)sizeof(AgesVehicleDesc),
                version = AgesVehicleH.AGES_VEHICLE_DESC_VERSION,
                flags = (uint)flags,
                wheel_count = (uint)wheelCount,
                differential = (int)differential,
                front_rear_split = frontRearSplit,
                drag_coefficient = dragCoefficient,
                downforce_coefficient = downforceCoefficient,
                drag_area = dragArea,
                sleep_threshold = sleepThreshold,
                sleep_slope_limit = sleepSlopeLimit,
                wheels = wheels,
            };
            if (engine != null)
            {
                d.engine = scratch.Alloc<AgesVehicleEngineDesc>(1);
                *d.engine = engine.Bake(scratch);
            }
            if (transmission != null)
            {
                d.transmission = scratch.Alloc<AgesVehicleTransmissionDesc>(1);
                *d.transmission = transmission.Bake();
            }
            if (steering != null)
            {
                d.steering = scratch.Alloc<AgesVehicleSteeringDesc>(1);
                *d.steering = steering.Bake(scratch);
            }
            if (arcade != null)
            {
                d.arcade = scratch.Alloc<AgesVehicleArcadeDesc>(1);
                *d.arcade = arcade.Bake();
            }
            if (input != null)
            {
                d.input = scratch.Alloc<AgesVehicleInputDesc>(1);
                *d.input = input.Bake(scratch);
            }
            d.aerofoil_count = (uint)Mathf.Min(aerofoils.Count, (int)AgesVehicleH.AGES_VEHICLE_MAX_AEROFOILS);
            if (d.aerofoil_count > 0)
            {
                d.aerofoils = scratch.Alloc<AgesVehicleAerofoilDesc>((int)d.aerofoil_count);
                for (int i = 0; i < d.aerofoil_count; i++) d.aerofoils[i] = aerofoils[i].Bake();
            }
            d.thruster_count = (uint)Mathf.Min(thrusters.Count, (int)AgesVehicleH.AGES_VEHICLE_MAX_THRUSTERS);
            if (d.thruster_count > 0)
            {
                d.thrusters = scratch.Alloc<AgesVehicleThrusterDesc>((int)d.thruster_count);
                for (int i = 0; i < d.thruster_count; i++) d.thrusters[i] = thrusters[i].Bake();
            }
            return d;
        }
    }
}
