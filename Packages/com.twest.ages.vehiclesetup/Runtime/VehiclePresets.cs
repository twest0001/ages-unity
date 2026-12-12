// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>The kinds of vehicle with a handling preset.</summary>
    public enum VehiclePresetKind
    {
        [Tooltip("A light truck with a bed: quick, rear-wheel drive, soft suspension.")] Pickup,
        [Tooltip("A heavy box truck: slow to start, stable, long stopping distance.")] BoxTruck,
        [Tooltip("A four-wheel-drive utility truck with a boom and basket: heavy, high, stiff against roll.")] BucketTruck,
    }

    /// <summary>The physical numbers behind a vehicle kind. Everything is in SI units.</summary>
    public sealed class VehiclePreset
    {
        public VehiclePresetKind kind;
        public string name;
        /// <summary>Total mass, kg.</summary>
        public float mass;
        /// <summary>Height of the centre of mass above the lowest point of the body, as a share of the body height.</summary>
        public float comHeight;
        /// <summary>Centre of mass along the wheelbase, -1 rear axle to +1 front axle.</summary>
        public float comForward;
        /// <summary>Suspension natural frequency (Hz): lower is softer.</summary>
        public float springHz;
        public float dampingRatio;
        /// <summary>Anti-roll between the wheels of an axle, 0-1.</summary>
        public float rollbar;
        public float maxRaise, maxDrop;
        public float maxSteer;
        /// <summary>Peak engine torque (N·m), rpm range and gearbox.</summary>
        public float engineTorque, maxRpm, idleRpm;
        public float[] gears;
        public float reverseGear;
        public float finalDrive;
        public float changeUpRpm, changeDownRpm;
        public bool allWheelDrive;
        /// <summary>All-wheel drive: 0 = all front, 1 = all rear.</summary>
        public float rearBias;
        /// <summary>Deceleration the brakes can reach, in g.</summary>
        public float brakeG;
        public float corneringStiffness;
        public float dragArea, dragCoefficient;
        /// <summary>Top speed for wheel-collider vehicles, m/s.</summary>
        public float topSpeed;
        /// <summary>Wheel-collider tyre grip.</summary>
        public float forwardGrip, sidewaysGrip;
        /// <summary>Seat positions (shares of the body bounds): driver and passengers.</summary>
        public int seats;
        /// <summary>Where the driver sits along the body, 0 rear to 1 front.</summary>
        public float cabAlong;
        /// <summary>Seat height above the lowest point of the body, as a share of the body height.</summary>
        public float seatHeight;
        public bool hasBoom;

        public static VehiclePreset Get(VehiclePresetKind kind)
        {
            switch (kind)
            {
                case VehiclePresetKind.BoxTruck:
                    return new VehiclePreset
                    {
                        kind = kind, name = "Box Truck", mass = 5500f, comHeight = 0.38f, comForward = 0.05f,
                        springHz = 1.1f, dampingRatio = 0.5f, rollbar = 0.3f, maxRaise = 0.14f, maxDrop = 0.18f, maxSteer = 32f,
                        engineTorque = 750f, maxRpm = 3200f, idleRpm = 700f, gears = new[] { 5.6f, 3.3f, 2.1f, 1.45f, 1.0f }, reverseGear = 5.0f,
                        finalDrive = 4.6f, changeUpRpm = 2700f, changeDownRpm = 1300f, allWheelDrive = false, rearBias = 1f,
                        brakeG = 0.55f, corneringStiffness = 200000f, dragArea = 6.5f, dragCoefficient = 0.6f, topSpeed = 28f,
                        forwardGrip = 1.2f, sidewaysGrip = 1.3f, seats = 2, cabAlong = 0.88f, seatHeight = 0.62f,
                    };
                case VehiclePresetKind.BucketTruck:
                    return new VehiclePreset
                    {
                        kind = kind, name = "Bucket Truck", mass = 7500f, comHeight = 0.34f, comForward = 0.0f,
                        springHz = 1.0f, dampingRatio = 0.55f, rollbar = 0.45f, maxRaise = 0.15f, maxDrop = 0.2f, maxSteer = 30f,
                        engineTorque = 850f, maxRpm = 3200f, idleRpm = 700f, gears = new[] { 5.8f, 3.4f, 2.2f, 1.5f, 1.0f }, reverseGear = 5.2f,
                        finalDrive = 4.8f, changeUpRpm = 2700f, changeDownRpm = 1300f, allWheelDrive = true, rearBias = 0.6f,
                        brakeG = 0.5f, corneringStiffness = 230000f, dragArea = 6.8f, dragCoefficient = 0.65f, topSpeed = 25f,
                        forwardGrip = 1.3f, sidewaysGrip = 1.4f, seats = 2, cabAlong = 0.86f, seatHeight = 0.55f, hasBoom = true,
                    };
                default:
                    return new VehiclePreset
                    {
                        kind = VehiclePresetKind.Pickup, name = "Pickup", mass = 2300f, comHeight = 0.38f, comForward = 0.1f,
                        springHz = 1.4f, dampingRatio = 0.45f, rollbar = 0.2f, maxRaise = 0.12f, maxDrop = 0.16f, maxSteer = 36f,
                        engineTorque = 520f, maxRpm = 5800f, idleRpm = 800f, gears = new[] { 4.2f, 2.5f, 1.65f, 1.2f, 1.0f, 0.8f }, reverseGear = 3.9f,
                        finalDrive = 3.7f, changeUpRpm = 4800f, changeDownRpm = 2000f, allWheelDrive = false, rearBias = 1f,
                        brakeG = 0.8f, corneringStiffness = 120000f, dragArea = 3.1f, dragCoefficient = 0.42f, topSpeed = 45f,
                        forwardGrip = 1.4f, sidewaysGrip = 1.4f, seats = 2, cabAlong = 0.72f, seatHeight = 0.55f,
                    };
            }
        }

        /// <summary>Spring rate (N/m) for the sprung mass on one wheel at <see cref="springHz"/>.</summary>
        public float SpringRate(int wheelCount)
        {
            float perWheel = mass / Mathf.Max(1, wheelCount);
            float w = 2f * Mathf.PI * springHz;
            return perWheel * w * w;
        }

        /// <summary>Brake torque (N·m) per wheel for <see cref="brakeG"/> at the given tyre radius.</summary>
        public float BrakeTorque(int wheelCount, float radius) => brakeG * 9.81f * mass * radius / Mathf.Max(1, wheelCount);
    }
}
