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
        [Tooltip("Point the source pose is scaled around: the origin or a bone.")]
        public AgesPivot pivot = AgesPivot.Origin;
        [AgesBone(AgesSide.Source)] public string pivotBone;
        [Tooltip("Move the pivot straight down to the floor before scaling.")]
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
        [Tooltip("Per-axis blend of the pelvis position toward the absolute source position.")]
        public Vector3 blendToAbsolute;
        [Range(0, 1)] public float floorConstraintWeight;
        [Tooltip("Offset in meters from the source pelvis bone to its crotch.")]
        public float sourceCrotchOffset;
        [Tooltip("Offset in meters from the target pelvis bone to its crotch.")]
        public float targetCrotchOffset;
        [Tooltip("Fade the pelvis motion near the ground, using the falloff height below.")]
        public bool useGroundFalloff;
        [Range(0, 1)] public float groundFalloffHeightPercent = 0.9f;
        [Range(0, 1)] public float rotationAlpha = 1f;
        [Tooltip("Rotation in degrees added to the pelvis in its own local space.")]
        public Vector3 rotationOffsetLocal;
        [Tooltip("Rotation in degrees added to the pelvis in world space.")]
        public Vector3 rotationOffsetGlobal;
        [Range(0, 1)] public float translationAlpha = 1f;
        [Tooltip("Translation in meters added to the pelvis in its own local space.")]
        public Vector3 translationOffsetLocal;
        [Tooltip("Translation in meters added to the pelvis in world space.")]
        public Vector3 translationOffsetGlobal;
        [Range(0, 1)] public float blendToSourceTranslation;
        [Tooltip("Per-axis weights of the blend toward the source translation.")]
        public Vector3 blendToSourceWeights = Vector3.one;
        [Tooltip("Scale applied to horizontal pelvis motion; 1 keeps the source motion.")]
        public float scaleHorizontal = 1f;
        [Tooltip("Scale applied to vertical pelvis motion; 1 keeps the source motion.")]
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
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled = true;
        [Tooltip("How rotations are copied from the source chain, such as interpolated or one to one.")]
        public AgesFkRotation rotationMode = AgesFkRotation.Interpolated;
        [Range(0, 1)] public float rotationAlpha = 1f;
        [Tooltip("How translations are copied from the source chain; none leaves them untouched.")]
        public AgesFkTranslation translationMode = AgesFkTranslation.None;
        [Range(0, 1)] public float translationAlpha = 1f;
    }

    /// <summary>Copies each mapped chain's rotations. Chains not listed use the defaults.</summary>
    [Serializable]
    public sealed class FkChainsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_FK_CHAINS;
        public override Type NativeType => typeof(AgesRtFkChainsSettings);
        [Tooltip("Chains this op controls; chains not listed use the defaults.")]
        public List<AgesFkChain> chains = new List<AgesFkChain>();
    }

    [Serializable]
    public sealed class AgesIkChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled = true;
        [Range(0, 1)] public float blendToSource;
        [Range(0, 1)] public float blendToSourceTranslation = 1f;
        [Range(0, 1)] public float blendToSourceRotation;
        [Tooltip("Per-axis weights of the blend toward the source.")]
        public Vector3 blendToSourceWeights = Vector3.one;
        [Tooltip("Apply the pelvis offset to the source goals before the target goals are placed.")]
        public bool applyPelvisOffsetToSourceGoals;
        [Tooltip("Translation in meters added to the goal in world space.")]
        public Vector3 staticOffset;
        [Tooltip("Translation in meters added to the goal in its own local space.")]
        public Vector3 staticLocalOffset;
        [Tooltip("Rotation in degrees added to the goal.")]
        public Vector3 staticRotationOffset;
        [Tooltip("Scale applied to the vertical part of the goal's offset; 1 keeps the source.")]
        public float scaleVertical = 1f;
        [Tooltip("Scale of the chain's extension toward the goal; 1 keeps the source extension.")]
        public float extension = 1f;
    }

    /// <summary>Places the target's IK goals after the source's limbs.</summary>
    [Serializable]
    public sealed class IkChainsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_IK_CHAINS;
        public override Type NativeType => typeof(AgesRtIkChainsSettings);
        [Tooltip("Chains whose IK goals this op places.")]
        public List<AgesIkChain> chains = new List<AgesIkChain>();
    }

    [Serializable]
    public sealed class AgesRunIkChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled = true;
        [Range(0, 1)] public float chainPositionAlpha = 1f;
        [Range(0, 1)] public float chainRotationAlpha = 1f;
        [Tooltip("Use the final alphas below instead of the goal's own alphas.")]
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
        [Tooltip("Chains the op runs the solvers for.")]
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
        [Tooltip("Where the root motion comes from: the source root or the target pelvis.")]
        public AgesRootSource rootMotionSource = AgesRootSource.SourceRoot;
        [AgesBone] public string targetPelvis;
        [Tooltip("Turn the target root with the pelvis.")]
        public bool rotateWithPelvis;
        [Tooltip("Where the root height comes from: the source or snapped to the ground.")]
        public AgesRootHeight heightSource = AgesRootHeight.FromSource;
        [Tooltip("Offset added to the root; position in meters and rotation in degrees.")]
        public AgesOffset globalOffset = AgesOffset.Identity;
        [Tooltip("Keep the root's offset from the pelvis.")]
        public bool maintainOffsetFromPelvis = true;
        [Tooltip("Move child bones that are not retargeted along with the root.")]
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

        [Tooltip("Skeleton the bones are copied from: source or target.")]
        public AgesSkeletonSide copyFromSkeleton = AgesSkeletonSide.Target;
        [Tooltip("Pairs of a bone to copy from and the bone that follows it.")]
        public List<AgesBonePair> pairs = new List<AgesBonePair>();
        [Tooltip("Copy the position of the source bone.")]
        public bool copyTranslation = true;
        [Tooltip("How the position is copied: global, local, or with an offset.")]
        public AgesPinTranslation translationMode = AgesPinTranslation.CopyGlobal;
        [Tooltip("Copy the rotation of the source bone.")]
        public bool copyRotation = true;
        [Tooltip("How the rotation is copied: global or keeping the offset.")]
        public AgesPinRotation rotationMode = AgesPinRotation.CopyGlobal;
        [Tooltip("Copy the scale of the source bone.")]
        public bool copyScale = true;
        [Tooltip("Move the child bones along with the pinned bone.")]
        public bool propagateToChildren;
        [Tooltip("Offset added in world space; position in meters and rotation in degrees.")]
        public AgesOffset globalOffset = AgesOffset.Identity;
        [Tooltip("Offset added in the bone's local space; position in meters and rotation in degrees.")]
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

        [Tooltip("Chains whose feet are planted by this op.")]
        public List<AgesPlantChain> chains = new List<AgesPlantChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("m/s")] public float speedThreshold = 0.15f;
        [Tooltip("How a planted foot is pulled into place: spring or move towards.")]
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
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled = true;
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class StrideWarpingOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_STRIDE_WARPING;
        public override Type NativeType => typeof(AgesRtStrideWarpingSettings);

        [Tooltip("Chains the stride warp applies to.")]
        public List<AgesStrideChain> chains = new List<AgesStrideChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("How the warp direction is found: from the goals, a chain, or the root bone.")]
        public AgesWarpDirection directionSource = AgesWarpDirection.Goals;
        [AgesChain] public string directionChain;
        [Min(0)] public float warpForwards = 1f;
        [Tooltip("Sideways offset added to the stride, in meters.")]
        public float sidewaysOffset;
        [Min(0)] public float warpSplay = 1f;
    }

    [Serializable]
    public sealed class AgesFloorToe
    {
        [AgesBone] public string bone;
        [Tooltip("Length of the toe in meters.")]
        public float length = 0.04f;
        [AgesDegrees] public float yawOffset;
        [Tooltip("Vertical offset of the toe in meters.")]
        public float verticalOffset;
    }

    [Serializable]
    public sealed class AgesFloorChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled;
        [Range(0, 1)] public float alpha = 1f;
        [Range(0, 1)] public float maintainHeightOffset;
        [Tooltip("Use the foot shape below for floor contact.")]
        public bool useFoot;
        [Tooltip("Use the toe bones below for floor contact.")]
        public bool useToes;
        [Tooltip("Distance in meters from the foot's center to its inner side.")]
        public float footMedialOffset = 0.1f;
        [Tooltip("Distance in meters from the foot's center to its outer side.")]
        public float footLateralOffset = 0.1f;
        [Tooltip("Distance in meters from the foot's center to its heel.")]
        public float footHeelOffset = 0.1f;
        [Tooltip("Distance in meters from the foot's center to its toe.")]
        public float footToeOffset = 0.1f;
        [Tooltip("Vertical offset of the foot in meters.")]
        public float footVerticalOffset;
        [Range(0, 1)] public float toesAlpha = 1f;
        [Min(0)] public float toesResponsiveness = 0.02f;
        [Min(0)] public float toesCutoffFrequency = 8f;
        [Min(0)] public float toesVelocityCutoffFrequency = 1f;
        [Tooltip("Toe bones used for floor contact.")]
        public List<AgesFloorToe> toes = new List<AgesFloorToe>();
    }

    [Serializable]
    public sealed class FloorConstraintOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_FLOOR_CONSTRAINT;
        public override Type NativeType => typeof(AgesRtFloorConstraintSettings);

        [Tooltip("Chains the floor constraint applies to.")]
        public List<AgesFloorChain> chains = new List<AgesFloorChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("Height offset in meters used for the falloff of the constraint.")]
        public float heightFalloffOffset = 0.08f;
        [Tooltip("Distance in meters over which the constraint fades.")]
        public float heightFalloffDistance = 0.2f;
    }

    [Serializable]
    public sealed class AgesBlendChain
    {
        [AgesChain] public string targetChain;
        [Range(0, 1)] public float blendToSource;
        [Range(0, 1)] public float translationAlpha = 1f;
        [Range(0, 1)] public float rotationAlpha;
        [Tooltip("Share of the translation blended to the source on each axis, from 0 to 1.")]
        public Vector3 translationAxisAlpha = Vector3.one;
        [Range(0, 1)] public float applyPelvisOffset;
    }

    [Serializable]
    public sealed class BlendToSourceOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_BLEND_TO_SOURCE;
        public override Type NativeType => typeof(AgesRtBlendToSourceSettings);

        [Tooltip("Chains whose goals blend toward the source.")]
        public List<AgesBlendChain> chains = new List<AgesBlendChain>();
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AgesOffsetChain
    {
        [AgesChain] public string targetChain;
        [Range(0, 1)] public float alpha = 1f;
        [Tooltip("Translation in meters added to the goal in world space.")]
        public Vector3 globalTranslation;
        [Tooltip("Translation in meters added to the goal in its own local space.")]
        public Vector3 localTranslation;
        [Tooltip("Rotation in degrees added to the goal in world space.")]
        public Vector3 globalRotation;
        [Tooltip("Rotation in degrees added to the goal in its own local space.")]
        public Vector3 localRotation;
    }

    [Serializable]
    public sealed class OffsetGoalsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_OFFSET_GOALS;
        public override Type NativeType => typeof(AgesRtOffsetGoalsSettings);

        [Tooltip("Chains whose goals are offset.")]
        public List<AgesOffsetChain> chains = new List<AgesOffsetChain>();
        [Range(0, 1)] public float alpha = 1f;
        [Range(0, 1)] public float translationAlpha = 1f;
        [Range(0, 1)] public float rotationAlpha = 1f;
    }

    [Serializable]
    public sealed class AgesScaleChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Scale applied to the vertical part of the goal's offset.")]
        public float scaleVertical = 1f;
        [Tooltip("Scale applied to the horizontal part of the goal's offset.")]
        public float scaleHorizontal = 1f;
        [Tooltip("Scale applied along the direction of the chain.")]
        public float scaleAlongChain = 1f;
    }

    [Serializable]
    public sealed class ScaleGoalsOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_SCALE_GOALS;
        public override Type NativeType => typeof(AgesRtScaleGoalsSettings);

        [Tooltip("Chains whose goals are scaled.")]
        public List<AgesScaleChain> chains = new List<AgesScaleChain>();
        [Range(0, 1)] public float alpha = 1f;
    }

    [Serializable]
    public sealed class AgesStretchChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled;
        [Range(0, 1)] public float matchSourceLength;
        [Tooltip("Scale applied to the length of the chain; 1 keeps the target length.")]
        public float scaleChainLength = 1f;
    }

    [Serializable]
    public sealed class StretchChainOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_STRETCH_CHAIN;
        public override Type NativeType => typeof(AgesRtStretchChainSettings);
        [Tooltip("Chains this op stretches.")]
        public List<AgesStretchChain> chains = new List<AgesStretchChain>();
    }

    [Serializable]
    public sealed class AgesPoleChain
    {
        [AgesChain] public string targetChain;
        [Tooltip("Turn the chain off to skip it.")]
        public bool enabled;
        [Range(0, 1)] public float alignAlpha = 1f;
        [AgesDegrees] public float staticAngularOffset;
        [Tooltip("Keep the chain's existing angular offset instead of aligning exactly.")]
        public bool maintainOffset;
    }

    [Serializable]
    public sealed class AlignPoleOp : AgesRetargetOp
    {
        public override int Kind => AgesRetargetH.AGES_RETARGET_OP_ALIGN_POLE;
        public override Type NativeType => typeof(AgesRtAlignPoleSettings);

        [Tooltip("Chains whose poles are aligned.")]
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

        [Tooltip("Start from the pose the target already has.")]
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

        [Tooltip("Copy every curve of the source animation to the target.")]
        public bool copyAllSourceCurves = true;
        [Tooltip("Rename curves using the pairs below.")]
        public bool remapCurves = true;
        [Tooltip("Pairs of a source curve and the target curve it is copied to.")]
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
        [Tooltip("Reset the filter when playback restarts or jumps.")]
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
