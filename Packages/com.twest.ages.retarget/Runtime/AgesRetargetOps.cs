// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The op stack of a retargeter. Defaults are those of ages_retarget.h, in
// Unity's units (metres).
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Retarget
{
    /// <summary>One step from the source pose to the target pose; ops run in order.</summary>
    [Serializable]
    public abstract class AgesRetargetOp : AgesSettings
    {
        [HideInInspector] public bool disabled;
        [Tooltip("Unique within the stack; empty = the type's name.")] public string name;
        [Tooltip("Name of the op this one runs inside; empty = top level.")] public string parent;
        [Min(0), Tooltip("0 = every LOD; otherwise skipped when the instance's LOD is this or higher.")]
        public int lodThreshold;

        /// <summary>AGES_RETARGET_OP_*.</summary>
        public abstract int Kind { get; }
    }

    public enum AgesPivot
    {
        Origin = AgesRetargetDefsH.AGES_RT_PIVOT_ORIGIN,
        Bone = AgesRetargetDefsH.AGES_RT_PIVOT_BONE,
    }

    /// <summary>Scales the source pose, e.g. to the target's height.</summary>
    [Serializable]
    public sealed class ScaleSourceOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_SCALE_SOURCE;
        public override Type NativeType => typeof(AgesRtScaleSourceSettings);

        [Min(0)] public float scale = 1f;
        public AgesPivot pivot = AgesPivot.Origin;
        [AgesBone(AgesSide.Source)] public string pivotBone;
        public bool projectPivotToFloor;
    }

    /// <summary>Moves and turns the target pelvis after the source's.</summary>
    [Serializable]
    public sealed class PelvisMotionOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_PELVIS_MOTION;
        public override Type NativeType => typeof(AgesRtPelvisMotionSettings);

        [AgesBone(AgesSide.Source)] public string sourcePelvis;
        [AgesBone] public string targetPelvis;
        public Vector3 blendToAbsolute;
        [Range(0, 1)] public float floorConstraintWeight;
        public float sourceCrotchOffset;
        public float targetCrotchOffset;
        public bool useGroundFalloff;
        [Range(0, 1)] public float groundFalloffHeightPercent = 0.9f;
        [Range(0, 1)] public float rotationAlpha = 1f;
        public Vector3 rotationOffsetLocal;
        public Vector3 rotationOffsetGlobal;
        [Range(0, 1)] public float translationAlpha = 1f;
        public Vector3 translationOffsetLocal;
        public Vector3 translationOffsetGlobal;
        [Range(0, 1)] public float blendToSourceTranslation;
        public Vector3 blendToSourceWeights = Vector3.one;
        public float scaleHorizontal = 1f;
        public float scaleVertical = 1f;
        [Range(0, 1)] public float affectIkHorizontal = 1f;
        [Range(0, 1)] public float affectIkVertical;
    }

    public enum AgesFkRotation
    {
        None = AgesRetargetDefsH.AGES_RT_FK_ROT_NONE,
        Interpolated = AgesRetargetDefsH.AGES_RT_FK_ROT_INTERPOLATED,
        OneToOne = AgesRetargetDefsH.AGES_RT_FK_ROT_ONE_TO_ONE,
        OneToOneReversed = AgesRetargetDefsH.AGES_RT_FK_ROT_ONE_TO_ONE_REVERSED,
        MatchChain = AgesRetargetDefsH.AGES_RT_FK_ROT_MATCH_CHAIN,
        MatchScaledChain = AgesRetargetDefsH.AGES_RT_FK_ROT_MATCH_SCALED_CHAIN,
        CopyLocal = AgesRetargetDefsH.AGES_RT_FK_ROT_COPY_LOCAL,
    }

    public enum AgesFkTranslation
    {
        None = AgesRetargetDefsH.AGES_RT_FK_POS_NONE,
        GloballyScaled = AgesRetargetDefsH.AGES_RT_FK_POS_GLOBALLY_SCALED,
        Absolute = AgesRetargetDefsH.AGES_RT_FK_POS_ABSOLUTE,
        StretchUniform = AgesRetargetDefsH.AGES_RT_FK_POS_STRETCH_UNIFORM,
        StretchNonUniform = AgesRetargetDefsH.AGES_RT_FK_POS_STRETCH_NONUNIFORM,
        OrientAndScale = AgesRetargetDefsH.AGES_RT_FK_POS_ORIENT_AND_SCALE,
    }

    [Serializable]
    public sealed class AgesFkChain
    {
        [AgesChain] public string targetChain;
        public bool enabled = true;
        public AgesFkRotation rotationMode = AgesFkRotation.Interpolated;
        [Range(0, 1)] public float rotationAlpha = 1f;
        public AgesFkTranslation translationMode = AgesFkTranslation.None;
        [Range(0, 1)] public float translationAlpha = 1f;
    }

    /// <summary>Copies each mapped chain's rotations. Chains not listed use the defaults.</summary>
    [Serializable]
    public sealed class FkChainsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_FK_CHAINS;
        public override Type NativeType => typeof(AgesRtFkChainsSettings);
        public List<AgesFkChain> chains = new List<AgesFkChain>();
    }

    [Serializable]
    public sealed class AgesIkChain
    {
        [AgesChain] public string targetChain;
        public bool enabled = true;
        [Range(0, 1)] public float blendToSource;
        [Range(0, 1)] public float blendToSourceTranslation = 1f;
        [Range(0, 1)] public float blendToSourceRotation;
        public Vector3 blendToSourceWeights = Vector3.one;
        public bool applyPelvisOffsetToSourceGoals;
        public Vector3 staticOffset;
        public Vector3 staticLocalOffset;
        public Vector3 staticRotationOffset;
        public float scaleVertical = 1f;
        public float extension = 1f;
    }

    /// <summary>Places the target's IK goals after the source's limbs.</summary>
    [Serializable]
    public sealed class IkChainsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_IK_CHAINS;
        public override Type NativeType => typeof(AgesRtIkChainsSettings);
        public List<AgesIkChain> chains = new List<AgesIkChain>();
    }

    [Serializable]
    public sealed class AgesRunIkChain
    {
        [AgesChain] public string targetChain;
        public bool enabled = true;
        [Range(0, 1)] public float chainPositionAlpha = 1f;
        [Range(0, 1)] public float chainRotationAlpha = 1f;
        public bool overrideGoalAlpha;
        [Range(0, 1)] public float finalPositionAlpha = 1f;
        [Range(0, 1)] public float finalRotationAlpha = 1f;
    }

    /// <summary>Runs the target rig's solvers (or another rig's) on the goals.</summary>
    [Serializable]
    public sealed class RunIkOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_RUN_IK;
        public override Type NativeType => typeof(AgesRtRunIkSettings);
        [Tooltip("Empty = the target rig.")] public AgesRig rig;
        public List<AgesRunIkChain> chains = new List<AgesRunIkChain>();
    }

    public enum AgesRootSource
    {
        SourceRoot = AgesRetargetDefsH.AGES_RT_ROOT_FROM_SOURCE_ROOT,
        TargetPelvis = AgesRetargetDefsH.AGES_RT_ROOT_FROM_TARGET_PELVIS,
    }

    public enum AgesRootHeight
    {
        FromSource = AgesRetargetDefsH.AGES_RT_ROOT_HEIGHT_FROM_SOURCE,
        SnapToGround = AgesRetargetDefsH.AGES_RT_ROOT_HEIGHT_SNAP_GROUND,
    }

    [Serializable]
    public sealed class RootMotionOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_ROOT_MOTION;
        public override Type NativeType => typeof(AgesRtRootMotionSettings);

        [AgesBone(AgesSide.Source)] public string sourceRoot;
        [AgesBone] public string targetRoot;
        public AgesRootSource rootMotionSource = AgesRootSource.SourceRoot;
        [AgesBone] public string targetPelvis;
        public bool rotateWithPelvis;
        public AgesRootHeight heightSource = AgesRootHeight.FromSource;
        public AgesOffset globalOffset = AgesOffset.Identity;
        public bool maintainOffsetFromPelvis = true;
        public bool propagateToNonRetargetedChildren = true;
    }

    public enum AgesPinTranslation
    {
        CopyGlobal = AgesRetargetDefsH.AGES_RT_PIN_POS_COPY_GLOBAL,
        CopyLocal = AgesRetargetDefsH.AGES_RT_PIN_POS_COPY_LOCAL,
        CopyLocalRelativeOffset = AgesRetargetDefsH.AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_OFFSET,
        CopyLocalRelativeScaled = AgesRetargetDefsH.AGES_RT_PIN_POS_COPY_LOCAL_RELATIVE_SCALED,
        CopyGlobalKeepOffset = AgesRetargetDefsH.AGES_RT_PIN_POS_COPY_GLOBAL_KEEP_OFFSET,
    }

    public enum AgesPinRotation
    {
        CopyGlobal = AgesRetargetDefsH.AGES_RT_PIN_ROT_COPY_GLOBAL,
        KeepOffset = AgesRetargetDefsH.AGES_RT_PIN_ROT_KEEP_OFFSET,
    }

    public enum AgesSkeletonSide
    {
        Source = AgesRetargetH.AGES_RT_SOURCE,
        Target = AgesRetargetH.AGES_RT_TARGET,
    }

    [Serializable]
    public sealed class AgesBonePair
    {
        [AgesBone(AgesSide.CopyFrom)] public string copyFrom;
        [AgesBone] public string copyTo;
    }

    /// <summary>Makes bones follow other bones (IK helper bones, props).</summary>
    [Serializable]
    public sealed class PinBoneOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_PIN_BONE;
        public override Type NativeType => typeof(AgesRtPinBoneSettings);

        public AgesSkeletonSide copyFromSkeleton = AgesSkeletonSide.Target;
        public List<AgesBonePair> pairs = new List<AgesBonePair>();
        public bool copyTranslation = true;
        public AgesPinTranslation translationMode = AgesPinTranslation.CopyGlobal;
        public bool copyRotation = true;
        public AgesPinRotation rotationMode = AgesPinRotation.CopyGlobal;
        public bool copyScale = true;
        public bool propagateToChildren;
        public AgesOffset globalOffset = AgesOffset.Identity;
        public AgesOffset localOffset = AgesOffset.Identity;
    }

    public enum AgesPlantMethod
    {
        Spring = AgesRetargetDefsH.AGES_RT_PLANT_SPRING,
        MoveTowards = AgesRetargetDefsH.AGES_RT_PLANT_MOVE_TOWARDS,
    }

    [Serializable]
    public sealed class AgesPlantChain
    {
        [AgesChain] public string targetChain;
        [Range(0, 1)] public float alpha = 1f;
        [AgesCurve, Tooltip("The source clip's speed curve for this limb.")] public string speedCurve;
    }

    /// <summary>Keeps planted feet still while the source says they are planted.</summary>
    [Serializable]
    public sealed class SpeedPlantingOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_SPEED_PLANTING;
        public override Type NativeType => typeof(AgesRtSpeedPlantingSettings);

        public List<AgesPlantChain> chains = new List<AgesPlantChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("m/s")] public float speedThreshold = 0.15f;
        public AgesPlantMethod blendMethod = AgesPlantMethod.Spring;
        [Tooltip("m/s")] public float maxBlendSpeed = 9f;
        [Min(0)] public float timeToMaxSpeed = 0.2f;
        [Min(0)] public float arrivalSpeedGain = 10f;
        [Min(0)] public float springStrength = 3f;
        [Min(0)] public float stiffness = 250f;
    }

    public enum AgesWarpDirection
    {
        Goals = AgesRetargetDefsH.AGES_RT_WARP_DIR_GOALS,
        Chain = AgesRetargetDefsH.AGES_RT_WARP_DIR_CHAIN,
        RootBone = AgesRetargetDefsH.AGES_RT_WARP_DIR_ROOT_BONE,
    }

    [Serializable]
    public sealed class AgesStrideChain
    {
        [AgesChain] public string targetChain;
        public bool enabled = true;
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class StrideWarpingOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_STRIDE_WARPING;
        public override Type NativeType => typeof(AgesRtStrideWarpingSettings);

        public List<AgesStrideChain> chains = new List<AgesStrideChain>();
        [Range(0, 1)] public float alpha = 1f;
        public AgesWarpDirection directionSource = AgesWarpDirection.Goals;
        [AgesChain] public string directionChain;
        [Min(0)] public float warpForwards = 1f;
        public float sidewaysOffset;
        [Min(0)] public float warpSplay = 1f;
    }

    [Serializable]
    public sealed class AgesFloorToe
    {
        [AgesBone] public string bone;
        public float length = 0.04f;
        [AgesDegrees] public float yawOffset;
        public float verticalOffset;
    }

    [Serializable]
    public sealed class AgesFloorChain
    {
        [AgesChain] public string targetChain;
        public bool enabled;
        [Range(0, 1)] public float alpha = 1f;
        [Range(0, 1)] public float maintainHeightOffset;
        public bool useFoot;
        public bool useToes;
        public float footMedialOffset = 0.1f;
        public float footLateralOffset = 0.1f;
        public float footHeelOffset = 0.1f;
        public float footToeOffset = 0.1f;
        public float footVerticalOffset;
        [Range(0, 1)] public float toesAlpha = 1f;
        [Min(0)] public float toesResponsiveness = 0.02f;
        [Min(0)] public float toesCutoffFrequency = 8f;
        [Min(0)] public float toesVelocityCutoffFrequency = 1f;
        public List<AgesFloorToe> toes = new List<AgesFloorToe>();
    }

    [Serializable]
    public sealed class FloorConstraintOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_FLOOR_CONSTRAINT;
        public override Type NativeType => typeof(AgesRtFloorConstraintSettings);

        public List<AgesFloorChain> chains = new List<AgesFloorChain>();
        [Range(0, 1)] public float alpha = 1f;
        public float heightFalloffOffset = 0.08f;
        public float heightFalloffDistance = 0.2f;
    }

    [Serializable]
    public sealed class AgesBlendChain
    {
        [AgesChain] public string targetChain;
        [Range(0, 1)] public float blendToSource;
        [Range(0, 1)] public float translationAlpha = 1f;
        [Range(0, 1)] public float rotationAlpha;
        public Vector3 translationAxisAlpha = Vector3.one;
        [Range(0, 1)] public float applyPelvisOffset;
    }

    [Serializable]
    public sealed class BlendToSourceOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_BLEND_TO_SOURCE;
        public override Type NativeType => typeof(AgesRtBlendToSourceSettings);

        public List<AgesBlendChain> chains = new List<AgesBlendChain>();
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AgesOffsetChain
    {
        [AgesChain] public string targetChain;
        [Range(0, 1)] public float alpha = 1f;
        public Vector3 globalTranslation;
        public Vector3 localTranslation;
        public Vector3 globalRotation;
        public Vector3 localRotation;
    }

    [Serializable]
    public sealed class OffsetGoalsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_OFFSET_GOALS;
        public override Type NativeType => typeof(AgesRtOffsetGoalsSettings);

        public List<AgesOffsetChain> chains = new List<AgesOffsetChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Range(0, 1)] public float translationAlpha = 1f;
        [Range(0, 1)] public float rotationAlpha = 1f;
    }

    [Serializable]
    public sealed class AgesScaleChain
    {
        [AgesChain] public string targetChain;
        public float scaleVertical = 1f;
        public float scaleHorizontal = 1f;
        public float scaleAlongChain = 1f;
    }

    [Serializable]
    public sealed class ScaleGoalsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_SCALE_GOALS;
        public override Type NativeType => typeof(AgesRtScaleGoalsSettings);

        public List<AgesScaleChain> chains = new List<AgesScaleChain>();
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AgesStretchChain
    {
        [AgesChain] public string targetChain;
        public bool enabled;
        [Range(0, 1)] public float matchSourceLength;
        public float scaleChainLength = 1f;
    }

    [Serializable]
    public sealed class StretchChainOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_STRETCH_CHAIN;
        public override Type NativeType => typeof(AgesRtStretchChainSettings);
        public List<AgesStretchChain> chains = new List<AgesStretchChain>();
    }

    [Serializable]
    public sealed class AgesPoleChain
    {
        [AgesChain] public string targetChain;
        public bool enabled;
        [Range(0, 1)] public float alignAlpha = 1f;
        [AgesDegrees] public float staticAngularOffset;
        public bool maintainOffset;
    }

    [Serializable]
    public sealed class AlignPoleOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_ALIGN_POLE;
        public override Type NativeType => typeof(AgesRtAlignPoleSettings);

        public List<AgesPoleChain> chains = new List<AgesPoleChain>();
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AdditivePoseOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_ADDITIVE_POSE;
        public override Type NativeType => typeof(AgesRtAdditivePoseSettings);

        [AgesPose] public string pose;
        [Range(0, 1)] public float alpha = 1f;
        [AgesBone] public string pelvisBone;
    }

    /// <summary>Starts from the pose the target already has.</summary>
    [Serializable]
    public sealed class CopyBasePoseOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_COPY_BASE_POSE;
        public override Type NativeType => typeof(AgesRtCopyBasePoseSettings);

        public bool copyBasePose = true;
        [AgesBone, Tooltip("Empty = the whole skeleton.")] public string copyFromStart;
        [AgesBone, AgesCount("exclude_count")] public List<string> excludeBones = new List<string>();
    }

    [Serializable]
    public sealed class AgesCurvePair
    {
        [AgesCurve] public string sourceCurve;
        [AgesCurve] public string targetCurve;
    }

    [Serializable]
    public sealed class CurveRemapOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_CURVE_REMAP;
        public override Type NativeType => typeof(AgesRtCurveRemapSettings);

        public bool copyAllSourceCurves = true;
        public bool remapCurves = true;
        public List<AgesCurvePair> pairs = new List<AgesCurvePair>();
    }

    /// <summary>Smooths the rotation of some target bones.</summary>
    [Serializable]
    public sealed class FilterBoneOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_FILTER_BONE;
        public override Type NativeType => typeof(AgesRtFilterBoneSettings);

        [AgesBone] public List<string> bones = new List<string>();
        [Range(0, 1)] public float alpha = 1f;
        [Min(0)] public float responsiveness = 0.5f;
        [Min(0)] public float cutoffFrequency = 1.5f;
        [Min(0)] public float velocityCutoffFrequency = 20f;
        public bool resetOnPlayback = true;
    }

    /// <summary>Switches the retarget pose of either side.</summary>
    [Serializable]
    public sealed class RetargetPoseOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_RETARGET_POSE;
        public override Type NativeType => typeof(AgesRtRetargetPoseSettings);

        [AgesPose(AgesSide.Source), Tooltip("Empty = keep the current one.")] public string sourcePose;
        [AgesPose, Tooltip("Empty = keep the current one.")] public string targetPose;
    }
}
