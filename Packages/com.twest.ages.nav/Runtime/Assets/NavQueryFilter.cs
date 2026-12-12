// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Which areas paths may use and what each costs per unit length (never below 1).</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Query Filter", fileName = "NavQueryFilter")]
    [Ages.EditorKit.AgesDefaultAsset("Navigation")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavAsset.png")]
    public sealed class NavQueryFilter : ScriptableObject
    {
        [Tooltip("Area table whose area names the excluded list uses and whose costs apply.")]
        public NavAreaTable areaTable;
        [Tooltip("Area names from the table that paths may not enter.")]
        public string[] excluded = new string[0];

        public unsafe AgesNavFilter ToFilter()
        {
            var f = new AgesNavFilter
            {
                size = (uint)sizeof(AgesNavFilter),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                include_areas = ~1ul,
            };
            for (int i = 0; i < (int)AgesNavH.AGES_NAV_MAX_AREAS; i++) f.cost[i] = 1f;
            if (areaTable == null) return f;
            for (int i = 0; i < areaTable.areas.Count && i + NavAreaTable.FirstUserArea < (int)AgesNavH.AGES_NAV_MAX_AREAS; i++)
                f.cost[i + NavAreaTable.FirstUserArea] = Mathf.Max(1f, areaTable.areas[i].cost);
            foreach (var areaName in excluded)
            {
                int id = areaTable.IdOf(areaName);
                if (id >= 0) f.include_areas &= ~(1ul << id);
            }
            return f;
        }
    }
}
