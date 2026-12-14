// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// Counts the virtual geometry renderers that replace a LOD group. While the count is above zero the group is held at
    /// its first level (<see cref="LODGroup.ForceLOD"/>, not saved): the lower levels never show and nothing is culled by
    /// distance, the converted parts are hidden by their own renderers, and first-level parts that were not converted
    /// (too small, alpha tested) keep drawing as ordinary meshes. At zero the group switches and culls its levels again.
    /// Several converted parts of one object share their group this way.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // every Change(+1) is undone in OnDisable, so the counts return to zero on their own
    public static class VGLodGroupHides
    {
        static readonly Dictionary<LODGroup, int> s_Count = new Dictionary<LODGroup, int>();

        /// <summary>Number of renderers currently hiding the group.</summary>
        public static int Count(LODGroup group) => group != null && s_Count.TryGetValue(group, out int n) ? n : 0;

        public static void Change(LODGroup group, int delta)
        {
            if (ReferenceEquals(group, null)) return;
            if (group == null) { s_Count.Remove(group); return; }   // destroyed (game code dropped the group): forget it
            s_Count.TryGetValue(group, out int before);
            int after = Mathf.Max(0, before + delta);
            if (after == 0) s_Count.Remove(group); else s_Count[group] = after;
            if ((before > 0) != (after > 0)) Apply(group, after > 0);
        }

        static void Apply(LODGroup group, bool hide) => group.ForceLOD(hide ? 0 : -1);
    }
}
