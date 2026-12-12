// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using UnityEngine;

namespace Ages.Motion
{
    public enum AgesPoseWarpMode
    {
        /// <summary>You give the orientation angle and stride scale.</summary>
        Manual,
        /// <summary>Both are derived from the root motion against the velocity you want.</summary>
        FromVelocity,
    }

    [Serializable]
    public struct AgesLegBones
    {
        [Tooltip("IK foot bone the warp moves.")]
        public string ikFoot;
        [Tooltip("Foot bone of this leg.")]
        public string foot;
        [Tooltip("Thigh bone of this leg.")]
        public string thigh;
    }

    /// <summary>
    /// Turns the lower body toward the direction of travel and lengthens or
    /// shortens the stride, on top of whatever the character is playing.
    /// </summary>
    [AddComponentMenu("AGES/Motion/Pose Warping")]
    [DisallowMultipleComponent]
    [RequireComponent(typeof(AgesCharacter))]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesPoseWarping.png")]
    public sealed unsafe class AgesPoseWarping : MonoBehaviour, IAgesRootMotionModifier
    {
        [Header("Bones")]
        [Tooltip("Name of the root bone of the skeleton.")]
        public string rootBone = "";
        [Tooltip("Name of the pelvis bone, which turns with the lower body.")]
        public string pelvisBone = "";
        [Tooltip("Names of the spine bones that share the turn, from the pelvis upward.")]
        public List<string> spineBones = new List<string>();
        [Tooltip("Names of the IK foot bones that the stride warp moves.")]
        public List<string> ikFootBones = new List<string>();
        [Tooltip("Foot, thigh and IK foot bones of each leg.")]
        public List<AgesLegBones> legs = new List<AgesLegBones>();

        [Header("Orientation")]
        [Tooltip("Turn the lower body toward the direction of travel.")]
        public bool orientation = true;
        [Range(0, 1), Tooltip("Share of the turn taken by the spine.")]
        public float distributedBoneOrientationAlpha = 0.5f;
        [Tooltip("How fast the body turns toward the target direction; higher turns faster.")]
        public float rotationInterpSpeed = 10f;
        [Tooltip("How fast the correction is removed when root motion already turns the character; higher is faster.")]
        public float counterCompensateInterpSpeed = 45f;
        [Tooltip("Largest turn in degrees the warp may apply.")]
        [Range(0, 180)] public float maxCorrection = 180f;
        [Tooltip("Largest root motion turn in degrees per frame that the warp compensates for.")]
        [Range(0, 180)] public float maxRootMotionDeltaToCompensate = 45f;
        [Tooltip("Below this speed (m/s) nothing is turned.")]
        public float minRootMotionSpeed = 0.1f;
        [Tooltip("Angle in degrees between the movement and facing directions above which locomotion counts as moving sideways or backward.")]
        [Range(0, 180)] public float locomotionAngleDeltaThreshold = 90f;
        [Tooltip("Reduce the turn by the turn that root motion already makes.")]
        public bool counterCompensateByRootMotion = true;

        [Header("Stride")]
        [Tooltip("Lengthen or shorten the stride to match the wanted speed.")]
        public bool stride = true;
        [Tooltip("Smallest and largest stride scale allowed.")]
        public Vector2 strideScaleClamp = new Vector2(0f, 10f);
        [Tooltip("Tilt the feet to match the floor normal.")]
        public bool orientToFloor = true;
        [Tooltip("Adjust the IK feet using the thigh bones.")]
        public bool compensateIkByThigh = true;
        [Tooltip("Keep the IK feet within what the animated legs can reach.")]
        public bool clampIkByFk = true;
        [Tooltip("Skip warping while the animation has no root motion.")]
        public bool disableWithoutRootMotion = true;

        [Header("Input")]
        [Tooltip("Manual: you give the orientation angle and stride scale. From Velocity: they are derived from the wanted velocity.")]
        public AgesPoseWarpMode mode = AgesPoseWarpMode.FromVelocity;
        [Tooltip("Strength of the warp, 0 to 1; 0 leaves the animation as it is.")]
        [Range(0, 1)] public float weight = 1f;
        [Range(-180, 180), Tooltip("Manual: degrees about up.")]
        public float orientationAngle;
        [Tooltip("Manual: 1 = unchanged.")]
        public float strideScale = 1f;
        [Tooltip("From Velocity: the world velocity (m/s) the character should move at.")]
        public Vector3 locomotionVelocity;
        [Tooltip("Direction of the floor surface normal, used to tilt the feet.")]
        public Vector3 floorNormal = Vector3.up;

        public AgesCharacter Character { get; private set; }
        internal AgesPoseWarper Instance { get; private set; }

        // Root motion of the last frame (model space) and what the warper made of it.
        internal Vector3 LastDeltaPosition;
        internal Quaternion LastDeltaRotation = Quaternion.identity;
        internal float LastDeltaTime;
        internal Vector3 CorrectedDeltaPosition;
        internal Quaternion CorrectedDeltaRotation = Quaternion.identity;
        internal bool HasCorrection;

        AgesPoseWarpingStage _stage;

        void OnEnable()
        {
            if (Application.isPlaying) Attach(AgesAnimationWorld.Instance);
        }

        void Start()
        {
            if (Application.isPlaying) Attach(AgesAnimationWorld.Instance);
        }

        void OnDisable() => Detach();

        /// <summary>Creates the native warper. Waits until a skeleton is set.</summary>
        public void Attach(AgesAnimationWorld world)
        {
            if (_stage != null || world == null) return;
            Character = GetComponent<AgesCharacter>();
            if (Character == null || Character.skeleton == null || !Character.skeleton.IsCooked) return;
            Create(Character.skeleton);
            _stage = world.Stage<AgesPoseWarpingStage>();
            _stage.Add(this);
            Character.RootMotionModifiers.Add(this);
        }

        public void Detach()
        {
            if (_stage == null) return;
            _stage.Remove(this);
            _stage = null;
            if (Character != null) Character.RootMotionModifiers.Remove(this);
            Destroy();
            HasCorrection = false;
        }

        /// <summary>Applies changed bones or settings.</summary>
        public void Rebuild()
        {
            if (_stage == null) return;
            Destroy();
            Create(Character.skeleton);
        }

        void Destroy()
        {
            if (Instance.id == 0) return;
            var library = AgesMotionLibrary.Handle;
            library.Complete();
            library.Api.pose_warper_destroy(library.Context, Instance);
            Instance = default;
        }

        void Create(AgesSkeleton skeleton)
        {
            var library = AgesMotionLibrary.Handle;
            AgesAssets.Register(library, skeleton);
            var spine = Indices(skeleton, spineBones);
            var feet = Indices(skeleton, ikFootBones);
            var strideLegs = new List<AgesStrideLeg>();
            foreach (var leg in legs)
            {
                int ik = Index(skeleton, leg.ikFoot), foot = Index(skeleton, leg.foot), thigh = Index(skeleton, leg.thigh);
                if (ik >= 0 && foot >= 0 && thigh >= 0) strideLegs.Add(new AgesStrideLeg { ik_foot = ik, foot = foot, thigh = thigh });
            }
            var legArray = strideLegs.ToArray();

            uint features = 0;
            if (orientation) features |= AgesMotionH.AGES_POSE_WARP_ORIENTATION;
            if (stride && legArray.Length > 0) features |= AgesMotionH.AGES_POSE_WARP_STRIDE;
            uint orientationFlags = counterCompensateByRootMotion ? AgesMotionDefsH.AGES_ORIENT_COUNTER_COMPENSATE_BY_ROOT_MOTION : 0;
            uint strideFlags = 0;
            if (orientToFloor) strideFlags |= AgesMotionDefsH.AGES_STRIDE_ORIENT_TO_FLOOR;
            if (compensateIkByThigh) strideFlags |= AgesMotionDefsH.AGES_STRIDE_COMPENSATE_IK_BY_THIGH;
            if (clampIkByFk) strideFlags |= AgesMotionDefsH.AGES_STRIDE_CLAMP_IK_BY_FK;
            if (disableWithoutRootMotion) strideFlags |= AgesMotionDefsH.AGES_STRIDE_DISABLE_NO_ROOT_MOTION;

            fixed (int* spinePtr = spine)
            fixed (int* feetPtr = feet)
            fixed (AgesStrideLeg* legPtr = legArray)
            {
                var orientationSettings = new AgesOrientationWarpSettings
                {
                    size = (uint)sizeof(AgesOrientationWarpSettings),
                    version = AgesMotionDefsH.AGES_ORIENTATION_WARP_SETTINGS_VERSION,
                    distributed_bone_orientation_alpha = distributedBoneOrientationAlpha,
                    rotation_interp_speed = rotationInterpSpeed,
                    counter_compensate_interp_speed = counterCompensateInterpSpeed,
                    max_correction = maxCorrection * Mathf.Deg2Rad,
                    max_root_motion_delta_to_compensate = maxRootMotionDeltaToCompensate * Mathf.Deg2Rad,
                    min_root_motion_speed = minRootMotionSpeed,
                    locomotion_angle_delta_threshold = locomotionAngleDeltaThreshold * Mathf.Deg2Rad,
                    flags = orientationFlags,
                };
                var strideSettings = new AgesStrideWarpSettings
                {
                    size = (uint)sizeof(AgesStrideWarpSettings),
                    version = AgesMotionDefsH.AGES_STRIDE_WARP_SETTINGS_VERSION,
                    stride_scale_min = strideScaleClamp.x,
                    stride_scale_max = strideScaleClamp.y,
                    flags = strideFlags,
                };
                var desc = new AgesPoseWarperDesc
                {
                    size = (uint)sizeof(AgesPoseWarperDesc),
                    version = AgesMotionH.AGES_POSE_WARPER_DESC_VERSION,
                    skeleton = skeleton.Id,
                    features = features,
                    root_bone = Mathf.Max(0, Index(skeleton, rootBone)),
                    spine_bones = spinePtr,
                    spine_count = (uint)spine.Length,
                    ik_foot_bones = feetPtr,
                    ik_foot_count = (uint)feet.Length,
                    legs = legPtr,
                    leg_count = (uint)legArray.Length,
                    pelvis_bone = Mathf.Max(0, Index(skeleton, pelvisBone)),
                    orientation_settings = &orientationSettings,
                    stride_settings = &strideSettings,
                };
                AgesPoseWarper warper;
                library.Complete();
                AgesCore.Check(library.Api.pose_warper_create(library.Context, &desc, &warper), "pose_warper_create");
                Instance = warper;
            }
        }

        static int Index(AgesSkeleton skeleton, string bone) =>
            string.IsNullOrEmpty(bone) ? -1 : skeleton.FindBone(bone);

        int[] Indices(AgesSkeleton skeleton, List<string> bones)
        {
            var found = new List<int>(bones.Count);
            foreach (var bone in bones)
            {
                int i = Index(skeleton, bone);
                if (i >= 0) found.Add(i);
                else Debug.LogWarning($"[ages] {name}: pose warping bone '{bone}' is not in {skeleton.name}", this);
            }
            return found.ToArray();
        }

        public void ModifyRootMotion(AgesCharacter character, float deltaTime, ref Vector3 deltaPosition, ref Quaternion deltaRotation)
        {
            var position = deltaPosition;
            var rotation = deltaRotation;
            if (HasCorrection)
            {
                // The warp ran on last frame's motion; apply the same change to this one.
                if (LastDeltaPosition.sqrMagnitude > 1e-10f && CorrectedDeltaPosition.sqrMagnitude > 1e-10f)
                    deltaPosition = Quaternion.FromToRotation(LastDeltaPosition, CorrectedDeltaPosition) * deltaPosition
                        * (CorrectedDeltaPosition.magnitude / LastDeltaPosition.magnitude);
                deltaRotation = CorrectedDeltaRotation * Quaternion.Inverse(LastDeltaRotation) * deltaRotation;
            }
            LastDeltaPosition = position;
            LastDeltaRotation = rotation;
            LastDeltaTime = deltaTime;
        }
    }
}
