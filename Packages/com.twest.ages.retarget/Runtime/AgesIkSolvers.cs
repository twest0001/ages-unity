// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The IK solver stack of a rig. Defaults are those of ages_retarget.h, in
// Unity's units (metres).
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Retarget
{
    /// <summary>One solver of a rig; solvers run in order.</summary>
    [Serializable]
    public abstract class AgesIkSolver : AgesSettings
    {
        [HideInInspector] public bool disabled;
        /// <summary>AGES_IK_SOLVER_*.</summary>
        public abstract int Kind { get; }
    }

    public enum AgesFbikRoot
    {
        PrePull = AgesRetargetDefsH.AGES_FBIK_ROOT_PREPULL,
        PinToInput = AgesRetargetDefsH.AGES_FBIK_ROOT_PIN_TO_INPUT,
        Free = AgesRetargetDefsH.AGES_FBIK_ROOT_FREE,
    }

    public enum AgesFbikLimit
    {
        Free = AgesRetargetDefsH.AGES_FBIK_LIMIT_FREE,
        Limited = AgesRetargetDefsH.AGES_FBIK_LIMIT_LIMITED,
        Locked = AgesRetargetDefsH.AGES_FBIK_LIMIT_LOCKED,
    }

    /// <summary>The limit kind about a bone's local x, y and z.</summary>
    [Serializable]
    public struct AgesAxisLimits
    {
        [Tooltip("Whether motion about the bone's local x, y, and z axes is free, limited, or locked.")]
        public AgesFbikLimit x, y, z;
    }

    public enum AgesBoneAxis
    {
        None = AgesAnimTypesH.AGES_BONE_AXIS_NONE,
        X = AgesAnimTypesH.AGES_BONE_AXIS_X,
        Y = AgesAnimTypesH.AGES_BONE_AXIS_Y,
        Z = AgesAnimTypesH.AGES_BONE_AXIS_Z,
        NegativeX = AgesAnimTypesH.AGES_BONE_AXIS_NEG_X,
        NegativeY = AgesAnimTypesH.AGES_BONE_AXIS_NEG_Y,
        NegativeZ = AgesAnimTypesH.AGES_BONE_AXIS_NEG_Z,
    }

    [Serializable]
    public sealed class AgesFbikGoal
    {
        [AgesGoal] public string goal;
        [Min(0), Tooltip("0 = pulls all the way to the root.")] public int chainDepth;
        [Range(0, 1)] public float strengthAlpha = 1f;
        [Range(0, 1)] public float pullChainAlpha = 1f;
        [Range(0, 1)] public float pinRotation = 1f;
    }

    [Serializable]
    public sealed class AgesFbikBone
    {
        [AgesBone] public string bone;
        [Range(0, 1)] public float rotationStiffness;
        [Range(0, 1)] public float positionStiffness;
        [Tooltip("Whether motion about each local axis of the bone is free, limited, or locked.")]
        public AgesAxisLimits limitType;
        [AgesDegrees] public Vector3 limitMin;
        [AgesDegrees] public Vector3 limitMax;
        [Tooltip("Pull the bone toward the preferred angles below.")]
        public bool usePreferredAngles;
        [AgesDegrees] public Vector3 preferredAngles;
    }

    /// <summary>Position-based full-body IK over any hierarchy.</summary>
    [Serializable]
    public sealed class FullBodySolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_FULL_BODY;
        public override Type NativeType => typeof(AgesFbikSettings);

        [AgesBone] public string rootBone;
        [Tooltip("Goals the solver pulls the bones toward.")]
        public List<AgesFbikGoal> goals = new List<AgesFbikGoal>();
        [Tooltip("Per-bone settings, such as stiffness and rotation limits.")]
        public List<AgesFbikBone> bones = new List<AgesFbikBone>();
        [Min(0)] public int iterations = 20;
        [Min(0)] public int subIterations;
        [Min(0)] public float massMultiplier = 1f;
        [Tooltip("Allow bones to stretch to reach their goals.")]
        public bool allowStretch;
        [Tooltip("How the root bone is treated: pulled before solving, pinned to its input pose, or free.")]
        public AgesFbikRoot rootBehavior = AgesFbikRoot.PrePull;
        [Range(0, 1)] public float prepullRotationAlpha;
        [Tooltip("Share of the pre-pull rotation applied on each axis, from 0 to 1.")]
        public Vector3 prepullRotationAxisAlpha = Vector3.one;
        [Range(0, 1)] public float prepullPositionAlpha = 1f;
        [Tooltip("Share of the pre-pull position applied on each axis, from 0 to 1.")]
        public Vector3 prepullPositionAxisAlpha = Vector3.one;
        [Range(0, 1)] public float pullChainAlpha = 1f;
        [AgesDegrees, Range(0, 180)] public float maxAngle = 30f;
        [Min(0)] public float overRelaxation = 1.3f;
    }

    /// <summary>Two or more bones reaching for a goal.</summary>
    [Serializable]
    public sealed class LimbSolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_LIMB;
        public override Type NativeType => typeof(AgesLimbSolverSettings);

        [AgesBone] public string startBone;
        [AgesBone] public string endBone;
        [AgesGoal] public string goal;
        [Min(0)] public float reachPrecision = 0.0001f;
        [Tooltip("Local axis the chain hinges about; none lets it bend freely.")]
        public AgesBoneAxis hingeAxis = AgesBoneAxis.None;
        [Min(1)] public int maxIterations = 12;
        [Tooltip("Turn on the minimum rotation angle limit below.")]
        public bool enableLimit;
        [AgesDegrees, Range(0, 180)] public float minRotationAngle = 15f;
        [Tooltip("Average the pull of the chain's bones instead of using only the end bone.")]
        public bool averagePull = true;
        [Range(0, 1)] public float pullDistribution = 0.5f;
        [Range(0, 1)] public float reachStepAlpha = 0.7f;
        [Tooltip("Correct twist along the chain after solving.")]
        public bool enableTwistCorrection;
        [Tooltip("Local bone axis that points forward when twist is corrected.")]
        public AgesBoneAxis twistForwardAxis = AgesBoneAxis.Y;
    }

    /// <summary>Turns a chain's bend plane toward a goal.</summary>
    [Serializable]
    public sealed class PoleSolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_POLE;
        public override Type NativeType => typeof(AgesPoleSolverSettings);

        [AgesBone] public string startBone;
        [AgesBone] public string endBone;
        [AgesGoal] public string aimAtGoal;
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AgesMoverGoal
    {
        [AgesGoal] public string goal;
        [Range(0, 1)] public float influence = 1f;
    }

    /// <summary>Moves a bone (a pelvis) with the average motion of some goals.</summary>
    [Serializable]
    public sealed class BodyMoverSolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_BODY_MOVER;
        public override Type NativeType => typeof(AgesBodyMoverSettings);

        [AgesBone] public string startBone;
        [Tooltip("Goals whose average motion moves the bone.")]
        public List<AgesMoverGoal> goals = new List<AgesMoverGoal>();
        [Range(0, 1)] public float positionAlpha = 1f;
        [Tooltip("Share of positive motion applied on each axis, from 0 to 1.")]
        public Vector3 positionAlphaPositive = Vector3.one;
        [Tooltip("Share of negative motion applied on each axis, from 0 to 1.")]
        public Vector3 positionAlphaNegative = Vector3.one;
        [Range(0, 1)] public float rotationAlpha = 1f;
        [Tooltip("Share of the rotation applied on each axis, from 0 to 1.")]
        public Vector3 rotationAxisAlpha = Vector3.one;
    }

    /// <summary>Puts a bone at a goal.</summary>
    [Serializable]
    public sealed class SetTransformSolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_SET_TRANSFORM;
        public override Type NativeType => typeof(AgesSetTransformSettings);

        [AgesGoal] public string goal;
        [AgesBone] public string bone;
        [Range(0, 1)] public float positionAlpha = 1f;
        [Range(0, 1)] public float rotationAlpha = 1f;
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("Move the child bones along with the bone.")]
        public bool propagateToChildren = true;
    }

    public enum AgesSquashMode
    {
        None = AgesRetargetDefsH.AGES_STRETCH_SQUASH_NONE,
        Uniform = AgesRetargetDefsH.AGES_STRETCH_SQUASH_UNIFORM,
        Bulge = AgesRetargetDefsH.AGES_STRETCH_SQUASH_BULGE,
    }

    public enum AgesStretchRotation
    {
        None = AgesRetargetDefsH.AGES_STRETCH_ROTATE_NONE,
        OrientToGoal = AgesRetargetDefsH.AGES_STRETCH_ROTATE_ORIENT_TO_GOAL,
    }

    /// <summary>A limb that may grow longer to reach its goal.</summary>
    [Serializable]
    public sealed class StretchLimbSolver : AgesIkSolver
    {
        public override int Kind => AgesRetargetH.AGES_IK_SOLVER_STRETCH_LIMB;
        public override Type NativeType => typeof(AgesStretchLimbSettings);

        [AgesBone] public string startBone;
        [AgesBone] public string endBone;
        [AgesGoal] public string goal;
        [Tooltip("Allow the limb to grow longer to reach its goal.")]
        public bool enableStretching = true;
        [Tooltip("Meters; negative = unlimited.")] public float maxStretchDistance = -1f;
        [Range(0, 1)] public float stretchStartPercent = 0.95f;
        [Tooltip("Whether the end of the limb turns to face the goal.")]
        public AgesStretchRotation rotationMode = AgesStretchRotation.OrientToGoal;
        [Range(0, 1)] public float rotateEndBoneWithGoal = 1f;
        [Min(1)] public int iterations = 8;
        [Tooltip("How the limb thickens as it shortens: none, uniform, or bulge.")]
        public AgesSquashMode squashMode = AgesSquashMode.Uniform;
        [Min(0)] public float squashStrength = 50f;
        [Tooltip("Bone-local; zero = each bone's current bend direction.")] public Vector3 squashDirection;
    }
}
