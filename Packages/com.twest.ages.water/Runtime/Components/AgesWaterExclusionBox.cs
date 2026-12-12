// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>A box with no water in it: a ship's hold, a tunnel.</summary>
    [AddComponentMenu("AGES/Water/Exclusion Box")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // kept by OnEnable/OnDisable
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesWaterExclusionBox : MonoBehaviour
    {
        [Tooltip("Center of the box in the local space of this object, in meters.")]
        public Vector3 center;
        [Tooltip("Size of the box along each local axis, in meters.")]
        public Vector3 size = Vector3.one * 2f;
        [Tooltip("Only this body; none = every body.")] public AgesWaterVolume only;

        internal static readonly List<AgesWaterExclusionBox> Active = new List<AgesWaterExclusionBox>();

        void OnEnable() => Active.Add(this);
        void OnDisable() => Active.Remove(this);

        void OnDrawGizmosSelected()
        {
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.color = new Color(1f, 0.5f, 0f, 1f);
            Gizmos.DrawWireCube(center, size);
        }
    }
}
