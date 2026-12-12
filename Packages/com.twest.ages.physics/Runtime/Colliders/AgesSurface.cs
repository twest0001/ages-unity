// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>How characters treat the collider next to this component (used by character queries).</summary>
    [AddComponentMenu("AGES/Physics/AGES Surface")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Surface.png")]
    public sealed class AgesSurface : MonoBehaviour
    {
        [Tooltip("Characters may not step up onto this shape.")] public bool noStepUp;
        [Tooltip("Use the walkable slope below instead of the character's own limit.")]
        public bool overrideWalkableSlope;
        [Range(0, 90), Tooltip("Steepest slope a character can walk on this shape, degrees.")] public float walkableSlope = 45f;

        void OnValidate()
        {
            if (TryGetComponent<AgesCollider>(out var c)) c.Refresh();
        }
    }
}
