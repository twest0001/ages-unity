// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Anim
{
    public enum AgesWindowKind
    {
        Marker = AgesAnimTypesH.AGES_CLIP_EVENT_MARKER,
        Window = AgesAnimTypesH.AGES_CLIP_EVENT_WINDOW,
        Sync = AgesAnimTypesH.AGES_CLIP_EVENT_SYNC,
        Warp = AgesAnimTypesH.AGES_CLIP_EVENT_WARP,
        MotionMatchingBlock = AgesAnimTypesH.AGES_CLIP_EVENT_MM_BLOCK,
        MotionMatchingExclude = AgesAnimTypesH.AGES_CLIP_EVENT_MM_EXCLUDE,
        MotionMatchingCost = AgesAnimTypesH.AGES_CLIP_EVENT_MM_COST_ADDEND,
        Contact = AgesAnimTypesH.AGES_CLIP_EVENT_CONTACT,
    }

    [Flags]
    public enum AgesWarpFlags
    {
        Translation = (int)AgesAnimTypesH.AGES_WARP_FLAG_TRANSLATION,
        IgnoreVertical = (int)AgesAnimTypesH.AGES_WARP_FLAG_IGNORE_VERTICAL,
        TargetAtFeet = (int)AgesAnimTypesH.AGES_WARP_FLAG_TO_FEET,
        Rotation = (int)AgesAnimTypesH.AGES_WARP_FLAG_ROTATION,
        RotateToFace = (int)AgesAnimTypesH.AGES_WARP_FLAG_ROTATE_FACING,
        RotateClamped = (int)AgesAnimTypesH.AGES_WARP_FLAG_ROTATE_CLAMPED,
        RotateConstant = (int)AgesAnimTypesH.AGES_WARP_FLAG_ROTATE_CONSTANT,
        SubtractRemaining = (int)AgesAnimTypesH.AGES_WARP_FLAG_SUBTRACT_REMAINING,
    }

    public enum AgesWarpMode
    {
        Skew = AgesAnimTypesH.AGES_WARP_MODE_SKEW,
        Scale = AgesAnimTypesH.AGES_WARP_MODE_SCALE,
    }

    /// <summary>One marker or window on a clip's timeline (our own authoring data).</summary>
    [Serializable]
    public struct AgesClipWindow
    {
        [Tooltip("What this entry is: a marker, a window, a sync point, a warp, a Motion Matching rule or a contact.")]
        public AgesWindowKind kind;
        [Tooltip("Event, sync marker or warp target name.")]
        public string name;
        [Tooltip("Time in seconds from the clip start where the window begins.")]
        public float start;
        [Tooltip("Time in seconds from the clip start where the window ends.")]
        public float end;
        [Tooltip("Cost added to poses in a Motion Matching Cost window.")]
        public float costAddend;
        [Tooltip("Bone of a Contact window.")]
        public string contactBone;
        [Tooltip("How a warp window bends the motion: Skew shifts it along the path, Scale stretches it.")]
        public AgesWarpMode warpMode;
        [Tooltip("Which parts of the motion a warp window adjusts, such as translation or rotation.")]
        public AgesWarpFlags warpFlags;
        [Tooltip("Factor on how long a rotation warp takes; 1 matches the window length.")]
        public float rotationTimeMultiplier;
        [Tooltip("Scale mode: factor on the window's translation; 0 = 1.")]
        public float translationScale;
        [Tooltip("Degrees per second; 0 = unlimited.")]
        public float maxRotationRate;

        public static AgesWarpFlags DefaultWarpFlags =>
            AgesWarpFlags.Translation | AgesWarpFlags.IgnoreVertical | AgesWarpFlags.TargetAtFeet | AgesWarpFlags.Rotation;
    }

    public enum AgesClipCompression
    {
        Raw = AgesAnimTypesH.AGES_CLIP_COMPRESS_RAW,
        Acl = AgesAnimTypesH.AGES_CLIP_COMPRESS_ACL,
        AclHighPrecision = AgesAnimTypesH.AGES_CLIP_COMPRESS_ACL_SAFE,
    }

    public enum AgesRootMotionMode
    {
        InPlace = AgesAnimTypesH.AGES_ROOT_MOTION_NONE,
        Extract = AgesAnimTypesH.AGES_ROOT_MOTION_EXTRACT,
        Keep = AgesAnimTypesH.AGES_ROOT_MOTION_KEEP,
    }

    /// <summary>An AnimationClip baked on a skeleton (DESIGN 9.5), plus its window markup.</summary>
    [CreateAssetMenu(menuName = "AGES/Animation Core/Clip", fileName = "Clip")]
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesClip.png")]
    public sealed class AgesClip : AgesCookedAsset
    {
        public AnimationClip source;
        public AgesSkeleton skeleton;
        [Tooltip("Samples per second; 0 = the source clip's frame rate.")]
        public float sampleRate;
        public AgesRootMotionMode rootMotion = AgesRootMotionMode.Extract;
        [Tooltip("Empty = Unity's root motion. Name a bone under the root when the clip moves that bone instead " +
                 "(hand-made generic clips): its motion becomes root motion and the bone stays at rest.")]
        public string rootMotionBone;
        public AgesClipCompression compression = AgesClipCompression.Acl;
        [Tooltip("Largest allowed position error, meters.")]
        public float maxError = 0.0001f;
        [Tooltip("Distance of the virtual vertex the error is measured at, meters.")]
        public float shellDistance = 0.1f;
        public List<AgesClipWindow> windows = new List<AgesClipWindow>();

        [SerializeField, HideInInspector] float m_Duration;
        [SerializeField, HideInInspector] int m_FrameCount;
        [SerializeField, HideInInspector] bool m_Looping;
        [SerializeField, HideInInspector] string[] m_CurveNames = Array.Empty<string>();

        public float Duration => m_Duration;
        public int FrameCount => m_FrameCount;
        public bool Looping => m_Looping;
        public IReadOnlyList<string> CurveNames => m_CurveNames;

        public void SetBakeInfo(float duration, int frameCount, bool looping, string[] curveNames)
        {
            m_Duration = duration;
            m_FrameCount = frameCount;
            m_Looping = looping;
            m_CurveNames = curveNames;
        }

        public override void CollectDependencies(List<AgesCookedAsset> into)
        {
            if (skeleton != null) into.Add(skeleton);
        }
    }
}
