// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Authoring settings in Unity terms (metres, degrees). Each one starts from the
// library's own defaults (settings_default) and writes only the authored fields
// over them, so fields the library adds later keep their defaults.
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Move
{
    /// <summary>Settings every mode shares (walk speed, slopes, steps, jump).</summary>
    [Serializable]
    public sealed class AgesCommonSettings
    {
        [Tooltip("Keep the capsule upright relative to gravity.")]
        public bool shouldRemainVertical = true;

        [Header("Speed and acceleration")]
        [Tooltip("Fastest speed in meters per second on the ground at full input.")]
        [AgesUnit("m/s"), Min(0)] public float maxSpeed = 8f;
        [Tooltip("How quickly the character speeds up toward its target velocity, in meters per second squared.")]
        [AgesUnit("m/s²"), Min(0)] public float acceleration = 40f;
        [Tooltip("How quickly the character slows down with no input, in meters per second squared.")]
        [AgesUnit("m/s²"), Min(0)] public float deceleration = 40f;
        [Tooltip("How quickly velocity turns towards input on the ground.")]
        [Min(0)] public float groundFriction = 8f;
        [Tooltip("Friction applied while braking on the ground; higher stops sooner.")]
        [Min(0)] public float brakingFriction = 8f;
        [Tooltip("Multiplier on the friction used while braking.")]
        [Min(0)] public float brakingFrictionFactor = 2f;
        [Tooltip("Use the braking friction above instead of the ground friction while braking.")]
        public bool useSeparateBrakingFriction = false;
        [Tooltip("Use the acceleration setting for moves that set a velocity directly.")]
        public bool useAccelerationForVelocityMove = true;
        [Tooltip("A partly pushed stick walks at that fraction of top speed. Off: Unreal's turning rule, " +
                 "where anything below about 0.9 is far slower than that.")]
        public bool analogSpeedProportional = true;

        [Header("Turning")]
        [Tooltip("How fast the character turns toward its target direction, in degrees per second.")]
        [AgesUnit("°/s"), Min(0)] public float turningRate = 500f;
        [Tooltip("Extra turning speed when the target direction is far from the current one; higher turns faster.")]
        [Min(0)] public float turningBoost = 8f;

        [Header("Floor and steps")]
        [AgesUnit("°"), Range(0, 90), Tooltip("Steeper surfaces cannot be stood on.")]
        public float maxWalkSlopeAngle = 44.765f;
        [Tooltip("Tallest step in meters the character can walk up.")]
        [AgesUnit("m"), Min(0)] public float maxStepHeight = 0.4f;
        [AgesUnit("m"), Min(0), Tooltip("How far below the capsule the floor is looked for.")]
        public float floorSweepDistance = 0.4f;
        [AgesUnit("m"), Min(0), Tooltip("0 = never perch on a ledge's edge.")]
        public float perchRadiusThreshold = 0f;
        [Tooltip("Check the floor with a box, so edges of ledges and steps do not tip the capsule.")]
        public bool useFlatBaseForFloorChecks = true;
        [Tooltip("Ignore the rotation of the surface the character stands on.")]
        public bool ignoreBaseRotation = false;

        [Header("Jumping")]
        [Tooltip("Speed in meters per second the character leaves the ground with when jumping.")]
        [AgesUnit("m/s"), Min(0)] public float jumpUpwardsSpeed = 5f;

        [Header("Mode names")]
        [Tooltip("Name of the mode used on the ground.")]
        public string groundMode = "walking";
        [Tooltip("Name of the mode used in the air.")]
        public string airMode = "falling";

        internal unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveCommonSettings>(AgesMoveH.AGES_MOVE_SETTINGS_COMMON);
            s.should_remain_vertical = B(shouldRemainVertical);
            s.ground_mode = AgesMoveConvert.Name(groundMode);
            s.air_mode = AgesMoveConvert.Name(airMode);
            s.max_walk_slope_cos = Mathf.Cos(maxWalkSlopeAngle * Mathf.Deg2Rad);
            s.floor_sweep_distance = floorSweepDistance;
            s.use_flat_base_for_floor_checks = B(useFlatBaseForFloorChecks);
            s.perch_radius_threshold = perchRadiusThreshold;
            s.max_step_height = maxStepHeight;
            s.max_speed = maxSpeed;
            s.use_acceleration_for_velocity_move = B(useAccelerationForVelocityMove);
            s.ground_friction = groundFriction;
            s.braking_friction = brakingFriction;
            s.braking_friction_factor = brakingFrictionFactor;
            s.use_separate_braking_friction = B(useSeparateBrakingFriction);
            s.deceleration = deceleration;
            s.acceleration = acceleration;
            s.turning_rate = turningRate * Mathf.Deg2Rad;
            s.turning_boost = turningBoost;
            s.ignore_base_rotation = B(ignoreBaseRotation);
            s.jump_upwards_speed = jumpUpwardsSpeed;
            s.analog_speed_proportional = B(analogSpeedProportional);
            return AgesCook.Temp(s);
        }

        /// <summary>The library's 5.9 defaults, converted back to authoring units.</summary>
        public static AgesCommonSettings Defaults()
        {
            var s = MoveSystem.Defaults<AgesMoveCommonSettings>(AgesMoveH.AGES_MOVE_SETTINGS_COMMON);
            return new AgesCommonSettings
            {
                shouldRemainVertical = s.should_remain_vertical != 0,
                maxWalkSlopeAngle = Mathf.Acos(Mathf.Clamp(s.max_walk_slope_cos, -1, 1)) * Mathf.Rad2Deg,
                floorSweepDistance = s.floor_sweep_distance,
                useFlatBaseForFloorChecks = s.use_flat_base_for_floor_checks != 0,
                perchRadiusThreshold = s.perch_radius_threshold,
                maxStepHeight = s.max_step_height,
                maxSpeed = s.max_speed,
                useAccelerationForVelocityMove = s.use_acceleration_for_velocity_move != 0,
                groundFriction = s.ground_friction,
                brakingFriction = s.braking_friction,
                brakingFrictionFactor = s.braking_friction_factor,
                useSeparateBrakingFriction = s.use_separate_braking_friction != 0,
                deceleration = s.deceleration,
                acceleration = s.acceleration,
                turningRate = s.turning_rate * Mathf.Rad2Deg,
                turningBoost = s.turning_boost,
                ignoreBaseRotation = s.ignore_base_rotation != 0,
                jumpUpwardsSpeed = s.jump_upwards_speed,
                analogSpeedProportional = s.analog_speed_proportional != 0,
            };
        }

        internal static uint B(bool v) => v ? 1u : 0u;
    }

    /// <summary>Crouch capsule and speed.</summary>
    [Serializable]
    public sealed class AgesStanceSettings
    {
        [AgesUnit("m"), Min(0.01f), Tooltip("Half the total capsule height while crouched.")]
        public float crouchHalfHeight = 0.55f;
        [Tooltip("Eye height in meters while crouched.")]
        [AgesUnit("m"), Min(0)] public float crouchedEyeHeight = 0.5f;
        [Tooltip("Top speed in meters per second while crouched.")]
        [AgesUnit("m/s"), Min(0)] public float crouchingMaxSpeed = 2f;
        [Tooltip("Acceleration in meters per second squared while crouched.")]
        [AgesUnit("m/s²"), Min(0)] public float crouchingMaxAcceleration = 20f;

        internal unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveStanceSettings>(AgesMoveH.AGES_MOVE_SETTINGS_STANCE);
            s.crouch_half_height = crouchHalfHeight;
            s.crouched_eye_height = crouchedEyeHeight;
            s.crouching_max_speed = crouchingMaxSpeed;
            s.crouching_max_acceleration = crouchingMaxAcceleration;
            return AgesCook.Temp(s);
        }

        public static AgesStanceSettings Defaults()
        {
            var s = MoveSystem.Defaults<AgesMoveStanceSettings>(AgesMoveH.AGES_MOVE_SETTINGS_STANCE);
            return new AgesStanceSettings
            {
                crouchHalfHeight = s.crouch_half_height, crouchedEyeHeight = s.crouched_eye_height,
                crouchingMaxSpeed = s.crouching_max_speed, crouchingMaxAcceleration = s.crouching_max_acceleration,
            };
        }
    }

    /// <summary>One mode of a movement set. The mode's name is what the sim and your code refer to.</summary>
    [Serializable]
    public abstract class AgesModeSettings
    {
        [Tooltip("Unique within the set. The common settings refer to modes by name.")]
        public string name;
        [Tooltip("Extra tags active while this mode is (the kind's own are implied).")]
        public List<string> tags = new List<string>();

        public abstract int Kind { get; }
        internal abstract unsafe void* Cook();
        /// <summary>Sets every field but the name and tags back to the 5.9 default.</summary>
        public abstract void ResetToDefaults();
    }

    [Serializable]
    public sealed class AgesWalkingModeSettings : AgesModeSettings
    {
        public enum FloorCheck { Always = 0, OnDynamicBase = 1 }

        [Tooltip("When standing still: check the floor every tick, or only on a moving base.")]
        public FloorCheck floorCheck = FloorCheck.OnDynamicBase;

        public AgesWalkingModeSettings() => name = "walking";
        public override int Kind => AgesMoveH.AGES_MOVE_MODE_WALKING;

        internal override unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveWalkingSettings>(Kind);
            s.floor_check_policy = (int)floorCheck;
            return AgesCook.Temp(s);
        }

        public override void ResetToDefaults() =>
            floorCheck = (FloorCheck)MoveSystem.Defaults<AgesMoveWalkingSettings>(Kind).floor_check_policy;
    }

    [Serializable]
    public sealed class AgesFallingModeSettings : AgesModeSettings
    {
        [Range(0, 1), Tooltip("How much of the ground acceleration is available in the air.")]
        public float airControl = 0.4f;
        [Tooltip("Deceleration in meters per second squared in the air with no input.")]
        [AgesUnit("m/s²"), Min(0)] public float fallingDeceleration = 2f;
        [Tooltip("Friction applied sideways while falling; 0 adds none.")]
        [Min(0)] public float lateralFriction = 0f;
        [Tooltip("Remove the downward speed when the character lands.")]
        public bool cancelVerticalSpeedOnLanding = true;

        [Header("Terminal speeds")]
        [Tooltip("Fastest sideways speed in meters per second while falling before it is slowed down.")]
        [AgesUnit("m/s"), Min(0)] public float terminalPlaneSpeed = 15f;
        [Tooltip("Deceleration in meters per second squared applied while above the terminal speeds.")]
        [AgesUnit("m/s²"), Min(0)] public float overTerminalDeceleration = 8f;
        [Tooltip("Limit the falling speed to the terminal vertical speed.")]
        public bool clampTerminalVerticalSpeed = true;
        [Tooltip("Fastest falling speed in meters per second when clamping is on.")]
        [AgesUnit("m/s"), Min(0)] public float terminalVerticalSpeed = 20f;
        [Tooltip("Deceleration in meters per second squared applied when falling faster than the terminal speed.")]
        [AgesUnit("m/s²"), Min(0)] public float verticalDeceleration = 40f;

        public AgesFallingModeSettings() => name = "falling";
        public override int Kind => AgesMoveH.AGES_MOVE_MODE_FALLING;

        internal override unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveFallingSettings>(Kind);
            s.cancel_vertical_speed_on_landing = AgesCommonSettings.B(cancelVerticalSpeedOnLanding);
            s.air_control_percentage = airControl;
            s.falling_deceleration = fallingDeceleration;
            s.falling_lateral_friction = lateralFriction;
            s.over_terminal_speed_falling_deceleration = overTerminalDeceleration;
            s.terminal_movement_plane_speed = terminalPlaneSpeed;
            s.should_clamp_terminal_vertical_speed = AgesCommonSettings.B(clampTerminalVerticalSpeed);
            s.vertical_falling_deceleration = verticalDeceleration;
            s.terminal_vertical_speed = terminalVerticalSpeed;
            return AgesCook.Temp(s);
        }

        public override void ResetToDefaults()
        {
            var s = MoveSystem.Defaults<AgesMoveFallingSettings>(Kind);
            cancelVerticalSpeedOnLanding = s.cancel_vertical_speed_on_landing != 0;
            airControl = s.air_control_percentage;
            fallingDeceleration = s.falling_deceleration;
            lateralFriction = s.falling_lateral_friction;
            overTerminalDeceleration = s.over_terminal_speed_falling_deceleration;
            terminalPlaneSpeed = s.terminal_movement_plane_speed;
            clampTerminalVerticalSpeed = s.should_clamp_terminal_vertical_speed != 0;
            verticalDeceleration = s.vertical_falling_deceleration;
            terminalVerticalSpeed = s.terminal_vertical_speed;
        }
    }

    [Serializable]
    public sealed class AgesFlyingModeSettings : AgesModeSettings
    {
        [Tooltip("Flying: respect the distance to walkable surfaces rather than ignoring them.")]
        public bool respectDistanceOverWalkableSurfaces = false;

        public AgesFlyingModeSettings() => name = "flying";
        public override int Kind => AgesMoveH.AGES_MOVE_MODE_FLYING;

        internal override unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveFlyingSettings>(Kind);
            s.respect_distance_over_walkable_surfaces = AgesCommonSettings.B(respectDistanceOverWalkableSurfaces);
            return AgesCook.Temp(s);
        }

        public override void ResetToDefaults() => respectDistanceOverWalkableSurfaces =
            MoveSystem.Defaults<AgesMoveFlyingSettings>(Kind).respect_distance_over_walkable_surfaces != 0;
    }

    /// <summary>Walking on Unity's NavMesh instead of sweeping against colliders.</summary>
    [Serializable]
    public sealed class AgesNavWalkingModeSettings : AgesModeSettings
    {
        public enum Projection { Closest = 0, Top = 1 }
        public enum OffNavMesh { SwitchToWalking = 0, MoveWithoutNavMesh = 1, DoNotMove = 2, RotateOnly = 3 }

        [Tooltip("Check for obstacles with a sweep while walking on the NavMesh.")]
        public bool sweepWhileNavWalking = true;
        [Tooltip("Project the character onto the collision geometry beneath the NavMesh position.")]
        public bool projectToGeometry = false;
        [Tooltip("Scale on the character's height for how far above the NavMesh the projection searches.")]
        [Min(0)] public float projectionHeightScaleUp = 0.67f;
        [Tooltip("Scale on the character's height for how far below the NavMesh the projection searches.")]
        [Min(0)] public float projectionHeightScaleDown = 1f;
        [Tooltip("Seconds between projections onto the geometry.")]
        [AgesUnit("s"), Min(0)] public float projectionInterval = 0.1f;
        [Tooltip("How fast the character follows the projected height; higher follows faster.")]
        [Min(0)] public float projectionInterpSpeed = 12f;
        [Tooltip("Which point of the geometry is used: the closest or the top.")]
        public Projection projection = Projection.Top;
        [Tooltip("What the character does when it leaves the NavMesh.")]
        public OffNavMesh offNavMesh = OffNavMesh.SwitchToWalking;
        [Tooltip("Slide along the edge of the NavMesh instead of stopping at it.")]
        public bool slideAlongNavMeshEdge = false;

        public AgesNavWalkingModeSettings() => name = "nav walking";
        public override int Kind => AgesMoveH.AGES_MOVE_MODE_NAV_WALKING;

        internal override unsafe void* Cook()
        {
            var s = MoveSystem.Defaults<AgesMoveNavWalkingSettings>(Kind);
            s.sweep_while_nav_walking = AgesCommonSettings.B(sweepWhileNavWalking);
            s.project_nav_mesh_walking = AgesCommonSettings.B(projectToGeometry);
            s.projection_height_scale_up = projectionHeightScaleUp;
            s.projection_height_scale_down = projectionHeightScaleDown;
            s.projection_interval = projectionInterval;
            s.projection_interp_speed = projectionInterpSpeed;
            s.project_to_geometry = (int)projection;
            s.off_nav_mesh = (int)offNavMesh;
            s.slide_along_nav_mesh_edge = AgesCommonSettings.B(slideAlongNavMeshEdge);
            return AgesCook.Temp(s);
        }

        public override void ResetToDefaults()
        {
            var s = MoveSystem.Defaults<AgesMoveNavWalkingSettings>(Kind);
            sweepWhileNavWalking = s.sweep_while_nav_walking != 0;
            projectToGeometry = s.project_nav_mesh_walking != 0;
            projectionHeightScaleUp = s.projection_height_scale_up;
            projectionHeightScaleDown = s.projection_height_scale_down;
            projectionInterval = s.projection_interval;
            projectionInterpSpeed = s.projection_interp_speed;
            projection = (Projection)s.project_to_geometry;
            offNavMesh = (OffNavMesh)s.off_nav_mesh;
            slideAlongNavMeshEdge = s.slide_along_nav_mesh_edge != 0;
        }
    }

    /// <summary>Temp-allocated copies for the cook call (freed by Unity at the end of the frame).</summary>
    static unsafe class AgesCook
    {
        public static void* Temp<T>(T value) where T : unmanaged
        {
            void* p = UnsafeUtility.Malloc(sizeof(T), 16, Allocator.Temp);
            *(T*)p = value;
            return p;
        }

        public static T* Array<T>(int count) where T : unmanaged
        {
            int bytes = Math.Max(1, count) * sizeof(T);
            void* p = UnsafeUtility.Malloc(bytes, 16, Allocator.Temp);
            UnsafeUtility.MemClear(p, bytes);
            return (T*)p;
        }
    }
}
