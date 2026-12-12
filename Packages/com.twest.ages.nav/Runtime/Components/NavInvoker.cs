// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Surfaces with buildAroundInvokers set keep the tiles around this built.</summary>
    [AddComponentMenu("AGES/Navigation/Nav Invoker")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class NavInvoker : MonoBehaviour
    {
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
    }
}
