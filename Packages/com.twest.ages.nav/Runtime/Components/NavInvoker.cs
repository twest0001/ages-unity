// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Surfaces with buildAroundInvokers set keep the tiles around this built.</summary>
    [AddComponentMenu("AGES/Navigation/Nav Invoker")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed class NavInvoker : MonoBehaviour
    {
        [Tooltip("Distance in meters around this object for which navmesh tiles are kept built.")]
        [Min(0f)] public float radius = 30f;

        static readonly List<NavInvoker> s_Live = new List<NavInvoker>();
        public static IReadOnlyList<NavInvoker> Live => s_Live;

        internal Vector3 builtAt = Vector3.positiveInfinity;

        void OnEnable()
        {
            builtAt = Vector3.positiveInfinity;
            s_Live.Add(this);
        }

        void OnDisable() => s_Live.Remove(this);

        void OnDrawGizmosSelected()
        {
            var c = transform.position;
            Gizmos.color = new Color(0.2f, 0.6f, 0.9f, 0.08f);
            Gizmos.DrawSphere(c, radius);
            Gizmos.color = new Color(0.2f, 0.6f, 0.9f, 0.9f);
            Gizmos.DrawWireSphere(c, radius);
        }
    }
}
