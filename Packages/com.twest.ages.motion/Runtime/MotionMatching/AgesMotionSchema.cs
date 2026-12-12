// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Motion
{
    public enum AgesChannelKind
    {
        Position = AgesMotionDefsH.AGES_MM_CH_POSITION,
        Velocity = AgesMotionDefsH.AGES_MM_CH_VELOCITY,
        Heading = AgesMotionDefsH.AGES_MM_CH_HEADING,
        Trajectory = AgesMotionDefsH.AGES_MM_CH_TRAJECTORY,
        Pose = AgesMotionDefsH.AGES_MM_CH_POSE,
        Curve = AgesMotionDefsH.AGES_MM_CH_CURVE,
        Phase = AgesMotionDefsH.AGES_MM_CH_PHASE,
        Distance = AgesMotionDefsH.AGES_MM_CH_DISTANCE,
        Padding = AgesMotionDefsH.AGES_MM_CH_PADDING,
        FilterCrossedLegs = AgesMotionDefsH.AGES_MM_CH_FILTER_CROSSED_LEGS,
    }

    [Flags]
    public enum AgesPoseFeatures
    {
        Velocity = (int)AgesMotionDefsH.AGES_MM_BONE_VELOCITY,
        Position = (int)AgesMotionDefsH.AGES_MM_BONE_POSITION,
        Rotation = (int)AgesMotionDefsH.AGES_MM_BONE_ROTATION,
        Phase = (int)AgesMotionDefsH.AGES_MM_BONE_PHASE,
    }

    [Flags]
    public enum AgesTrajectoryFeatures
    {
        Velocity = (int)AgesMotionDefsH.AGES_MM_TRAJ_VELOCITY,
        Position = (int)AgesMotionDefsH.AGES_MM_TRAJ_POSITION,
        VelocityDirection = (int)AgesMotionDefsH.AGES_MM_TRAJ_VELOCITY_DIRECTION,
        Facing = (int)AgesMotionDefsH.AGES_MM_TRAJ_FACING,
        VelocityHorizontal = (int)AgesMotionDefsH.AGES_MM_TRAJ_VELOCITY_HORIZONTAL,
        PositionHorizontal = (int)AgesMotionDefsH.AGES_MM_TRAJ_POSITION_HORIZONTAL,
        VelocityDirectionHorizontal = (int)AgesMotionDefsH.AGES_MM_TRAJ_VELOCITY_DIR_HORIZONTAL,
        FacingHorizontal = (int)AgesMotionDefsH.AGES_MM_TRAJ_FACING_HORIZONTAL,
    }

    public enum AgesChannelStripping
    {
        None = AgesMotionDefsH.AGES_MM_STRIP_NONE,
        KeepVertical = AgesMotionDefsH.AGES_MM_STRIP_HORIZONTAL,
        KeepHorizontal = AgesMotionDefsH.AGES_MM_STRIP_VERTICAL,
    }

    [Serializable]
    public sealed class AgesMotionBone
    {
        [Tooltip("Bone whose pose is compared.")]
        public string bone;
        [Tooltip("Which bone values are compared: position, rotation, velocity or phase.")]
        public AgesPoseFeatures features = AgesPoseFeatures.Position | AgesPoseFeatures.Velocity;
        [Tooltip("Importance of this bone in the search; higher makes it count more, 0 ignores it.")]
        [Min(0)] public float weight = 1f;
    }

    [Serializable]
    public sealed class AgesMotionTrajectoryPoint
    {
        [Tooltip("Seconds from now; negative = the past.")] public float offset;
        [Tooltip("Which trajectory values are compared at this point, such as position, velocity or facing.")]
        public AgesTrajectoryFeatures features = AgesTrajectoryFeatures.PositionHorizontal | AgesTrajectoryFeatures.FacingHorizontal;
        [Tooltip("Importance of this trajectory point in the search; higher makes it count more.")]
        [Min(0)] public float weight = 1f;
    }

    /// <summary>One feature the search compares.</summary>
    [Serializable]
    public sealed class AgesMotionChannel
    {
        [Tooltip("What this channel compares: position, velocity, heading, trajectory, pose, curve, phase or distance.")]
        public AgesChannelKind kind = AgesChannelKind.Pose;
        [Tooltip("Importance of this channel in the search; higher makes it count more, 0 ignores it.")]
        [Min(0)] public float weight = 1f;
        [Tooltip("Keep only part of the compared value: none, only the vertical part, or only the horizontal part.")]
        public AgesChannelStripping stripping;
        [Tooltip("Empty = the root.")] public string bone;
        [Tooltip("Measured relative to this bone; empty = the root.")] public string originBone;
        [Tooltip("Seconds from the current time at which the compared value is sampled.")]
        public float sampleTimeOffset;
        [Tooltip("Seconds from the current time at which the origin bone is sampled.")]
        public float originTimeOffset;
        [Tooltip("Velocity and heading: use the direction only.")] public bool directionOnly;
        [Tooltip("Curve name (Curve) or event name (Distance).")] public string curveOrEvent;
        [Tooltip("For Pose channels.")] public List<AgesMotionBone> bones = new List<AgesMotionBone>();
        [Tooltip("For Trajectory channels.")] public List<AgesMotionTrajectoryPoint> samples = new List<AgesMotionTrajectoryPoint>();
    }

    /// <summary>What motion matching compares: the channels of the pose and the trajectory.</summary>
    [CreateAssetMenu(menuName = "AGES/Motion/Motion Schema", fileName = "Motion Schema", order = 320)]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesMotionSchema.png")]
    public sealed partial class AgesMotionSchema : AgesCookedAsset
    {
        public AgesSkeleton skeleton;
        [Min(1), Tooltip("Poses per second kept in the database.")] public float sampleRate = 30f;
        public bool normalize = true;
        public List<AgesMotionChannel> channels = new List<AgesMotionChannel>();

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
        }
    }
}
