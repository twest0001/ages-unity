// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>
    /// The colliders (usually triggers) that make up a named volume set, for
    /// Volume tests. Put them on this object or its children.
    /// </summary>
    [AddComponentMenu("AGES/Environment Queries/Query Volume Set")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/QueryEntity.png")]
    [ExecuteAlways]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesQueryVolumeSet : MonoBehaviour
    {
        [Tooltip("Name that volume tests use to find this set; colliders on this object and its children belong to it.")]
        public string setName = "Volumes";

        static readonly List<AgesQueryVolumeSet> s_All = new List<AgesQueryVolumeSet>();
        Collider[] _colliders = Array.Empty<Collider>();

        void OnEnable()
        {
            _colliders = GetComponentsInChildren<Collider>();
            s_All.Add(this);
        }

        void OnDisable() => s_All.Remove(this);

        /// <summary>False with `empty` set when no volume carries the set id.</summary>
        internal static bool Contains(uint set, Vector3 point, bool exact, out bool empty)
        {
            empty = true;
            foreach (var v in s_All)
            {
                if (AgesCore.NameId(v.setName) != set) continue;
                foreach (var c in v._colliders)
                {
                    if (c == null || !c.enabled) continue;
                    empty = false;
                    // ClosestPoint is exact for box, sphere, capsule and convex mesh colliders.
                    if (exact ? (c.ClosestPoint(point) - point).sqrMagnitude < 1e-8f : c.bounds.Contains(point)) return true;
                }
            }
            return false;
        }
    }
}
