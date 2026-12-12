// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>
    /// Grip and surface id of a collider (and its children) for wheel traces. Without
    /// one, the collider's physics material dynamic friction is used, else the world's
    /// default friction.
    /// </summary>
    [AddComponentMenu("AGES/Vehicles/Vehicle Surface")]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/AgesVehicleSurface.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesVehicleSurface : MonoBehaviour
    {
        [Min(0), Tooltip("Surface friction coefficient. 0.7 is ordinary road; 0.1 to 0.2 is ice.")]
        public float friction = 0.7f;
        [Tooltip("Reported back on wheel contacts and events.")]
        public uint surfaceId = 1;

        /// <summary>Bumped on every change, so vehicle worlds drop their collider caches.</summary>
        internal static int Version { get; private set; } = 1;

        /// <summary>Call after changing values or colliders from code.</summary>
        public static void Invalidate() => Version++;

        void OnEnable() => Invalidate();
        void OnDisable() => Invalidate();
        void OnValidate() => Invalidate();
    }
}
