// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Move
{
    public enum AgesLayeredMoveKind
    {
        LinearVelocity = 1, JumpImpulse = 2, JumpTo = 3, MoveTo = 4, RadialImpulse = 5, Launch = 6, MultiJump = 7, RootMotion = 8,
    }

    public enum AgesMixMode { Additive = 0, OverrideVelocity = 1, OverrideAll = 2, OverrideAllButVertical = 3 }

    public enum AgesFinishVelocity { KeepLast = 0, SetVelocity = 1, ClampVelocity = 2 }

    /// <summary>
    /// A layered move preset: a timed push, launch, jump or path that mixes with the
    /// active mode's movement. Queue it with AgesCharacterMotor.QueueMove.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Movement/Layered Move", fileName = "LayeredMove")]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/LayeredMove.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    public sealed class AgesLayeredMoveAsset : ScriptableObject
    {
        [Tooltip("What the move does: a velocity, a jump, a move to a place, a radial push, a launch, a multi-jump or root motion.")]
        public AgesLayeredMoveKind kind = AgesLayeredMoveKind.LinearVelocity;

        [AgesUnit("s"), Tooltip("Below 0: no time limit (the move ends itself).")]
        public float duration = 0.2f;
        [Tooltip("How the move combines with the character's own movement: add to it, or override all or part of it.")]
        public AgesMixMode mixMode = AgesMixMode.OverrideVelocity;
        [Range(0, 255), Tooltip("Higher wins between overriding moves.")]
        public int priority = 5;
        [Tooltip("What the velocity becomes when the move ends: kept, set to a value, or clamped.")]
        public AgesFinishVelocity finishVelocity = AgesFinishVelocity.KeepLast;
        [Tooltip("Velocity in meters per second the character gets when the move ends, if finish velocity is Set Velocity.")]
        public Vector3 finishSetVelocity;
        [Tooltip("Highest speed in meters per second kept when the move ends, if finish velocity is Clamp Velocity.")]
        [AgesUnit("m/s"), Min(0)] public float finishClampVelocity = 8f;
        [Tooltip("Cancel the move later with CancelTag (e.g. Move.Dash).")]
        public string tag;

        [Tooltip("Velocity in m/s. With 'relative to start', x = right, y = up, z = forward of the character.")]
        public Vector3 velocity = new Vector3(0, 0, 12f);
        [Tooltip("Interpret the velocity relative to the character's facing at the start of the move.")]
        public bool relativeToStartFacing = true;
        [Tooltip("Follow the character's facing for the whole move.")]
        public bool alwaysRelative = false;
        [Tooltip("Name of a curve in the movement set scaling velocity over the move's time.")]
        public string magnitudeCurve;

        [AgesUnit("m/s"), Tooltip("Upwards speed held for the duration (jump impulse), or per air jump (multi-jump).")]
        public float upwardsSpeed = 7f;
        [Tooltip("Number of extra jumps allowed in the air, for multi-jump moves.")]
        [Min(0)] public int maximumInAirJumps = 1;

        [Tooltip("Horizontal distance in meters the jump covers.")]
        [AgesUnit("m")] public float jumpDistance = 4f;
        [Tooltip("Peak height in meters of the jump.")]
        [AgesUnit("m")] public float jumpHeight = 2f;

        [Tooltip("World position the move ends at.")]
        public Vector3 targetLocation;
        [Tooltip("Limit the speed to what the path needs, so the character cannot rush ahead of it.")]
        public bool restrictSpeedToExpected = true;
        [Tooltip("Vector curve in the set offsetting the path.")]
        public string pathOffsetCurve;
        [Tooltip("Float curve in the set remapping time.")]
        public string timeMappingCurve;

        [Tooltip("World position the impulse pushes from (or pulls to).")]
        public Vector3 location;
        [Tooltip("Distance in meters from the location within which the radial push has an effect.")]
        [AgesUnit("m"), Min(0)] public float radius = 5f;
        [Tooltip("Strength of the radial push in meters per second.")]
        [AgesUnit("m/s")] public float magnitude = 8f;
        [Tooltip("Push away from the location; off pulls toward it.")]
        public bool push = true;
        [Tooltip("Remove the vertical part of the push.")]
        public bool noVerticalVelocity;
        [Tooltip("Push along the fixed direction instead of away from the location.")]
        public bool useFixedDirection;
        [Tooltip("Direction of the push when a fixed direction is used.")]
        public Vector3 fixedDirection = Vector3.up;
        [Tooltip("Name of a curve in the movement set that scales the push by distance from the location.")]
        public string distanceFalloffCurve;

        [Tooltip("Velocity in meters per second the character is launched with.")]
        [AgesUnit("m/s")] public Vector3 launchVelocity = new Vector3(0, 12f, 0);
        [Tooltip("Mode to switch to on launch, e.g. falling. Empty: stay.")]
        public string forceMode = "falling";

        [Min(0), Tooltip("Scales the animation's root motion.")]
        public float rootMotionScale = 1f;

        public AgesMoveLayeredCommon Common() => new AgesMoveLayeredCommon
        {
            duration = duration, mix_mode = (int)mixMode, priority = (uint)Mathf.Clamp(priority, 0, 255),
            finish_velocity_mode = (int)finishVelocity, finish_set_velocity = finishSetVelocity.ToAges(),
            finish_clamp_velocity = finishClampVelocity,
        };

        /// <summary>Writes the kind's params struct; returns false for an unknown kind.</summary>
        internal unsafe bool Write(ref AgesParamsBuffer p)
        {
            var common = Common();
            switch (kind)
            {
                case AgesLayeredMoveKind.LinearVelocity:
                    p.Set(new AgesMoveLinearVelocityParams
                    {
                        common = common, velocity = velocity.ToAges(),
                        flags = (relativeToStartFacing ? AgesMoveDefsH.AGES_MOVE_VELOCITY_START_RELATIVE : 0u) |
                                (alwaysRelative ? AgesMoveDefsH.AGES_MOVE_VELOCITY_ALWAYS_RELATIVE : 0u),
                        magnitude_curve = AgesMoveConvert.Name(magnitudeCurve),
                    });
                    return true;
                case AgesLayeredMoveKind.JumpImpulse:
                    p.Set(new AgesMoveJumpImpulseParams { common = common, upwards_speed = upwardsSpeed });
                    return true;
                case AgesLayeredMoveKind.JumpTo:
                    p.Set(new AgesMoveJumpToParams
                    {
                        common = common, jump_distance = jumpDistance, jump_height = jumpHeight, use_actor_rotation = 1,
                        path_offset_curve = AgesMoveConvert.Name(pathOffsetCurve), time_mapping_curve = AgesMoveConvert.Name(timeMappingCurve),
                        jump_rotation = Quaternion.identity.ToAges(),
                    });
                    return true;
                case AgesLayeredMoveKind.MoveTo:
                    p.Set(new AgesMoveMoveToParams
                    {
                        common = common, target_location = targetLocation.ToAges(),
                        restrict_speed_to_expected = restrictSpeedToExpected ? 1u : 0u,
                        path_offset_curve = AgesMoveConvert.Name(pathOffsetCurve), time_mapping_curve = AgesMoveConvert.Name(timeMappingCurve),
                    });
                    return true;
                case AgesLayeredMoveKind.RadialImpulse:
                    p.Set(new AgesMoveRadialImpulseParams
                    {
                        common = common, location = location.ToAges(), radius = radius, magnitude = magnitude, is_push = push ? 1u : 0u,
                        no_vertical_velocity = noVerticalVelocity ? 1u : 0u, use_fixed_world_direction = useFixedDirection ? 1u : 0u,
                        fixed_world_direction = fixedDirection.normalized.ToAges(),
                        distance_falloff_curve = AgesMoveConvert.Name(distanceFalloffCurve),
                        magnitude_curve = AgesMoveConvert.Name(magnitudeCurve),
                    });
                    return true;
                case AgesLayeredMoveKind.Launch:
                    p.Set(new AgesMoveLaunchParams { common = common, launch_velocity = launchVelocity.ToAges(), force_mode = AgesMoveConvert.Name(forceMode) });
                    return true;
                case AgesLayeredMoveKind.MultiJump:
                    p.Set(new AgesMoveMultiJumpParams { common = common, maximum_in_air_jumps = maximumInAirJumps, upwards_speed = upwardsSpeed });
                    return true;
                case AgesLayeredMoveKind.RootMotion:
                    p.Set(new AgesMoveRootMotionParams { common = common, scale = rootMotionScale });
                    return true;
                default:
                    return false;
            }
        }
    }

    /// <summary>Stack storage for any params struct; sets its size and version header.</summary>
    internal unsafe struct AgesParamsBuffer
    {
        public fixed byte bytes[128];

        public void Set<T>(T value) where T : unmanaged
        {
            fixed (byte* p = bytes)
            {
                *(T*)p = value;
                ((uint*)p)[0] = (uint)sizeof(T);
                ((uint*)p)[1] = AgesMoveDefsH.AGES_MOVE_DEFS_VERSION;
            }
        }
    }
}
