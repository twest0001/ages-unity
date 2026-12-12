// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Move
{
    /// <summary>Per-surface overrides for the colliders on this object and its children.</summary>
    [AddComponentMenu("AGES/Movement/Motion Surface")]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/Surface.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    public sealed class AgesMotionSurface : MonoBehaviour
    {
        [Tooltip("Replace the movement set's steepest walkable slope on these colliders.")]
        public bool overrideWalkableAngle;
        [Tooltip("Steepest slope in degrees that counts as walkable on these colliders.")]
        [Range(0, 90)] public float walkableAngle = 45f;
        [Tooltip("Characters never step up onto these colliders.")]
        public bool refuseStepUp;
        [Tooltip("Your own surface id, reported with hits and impacts (0 = none).")]
        public uint surfaceId;
    }
}
