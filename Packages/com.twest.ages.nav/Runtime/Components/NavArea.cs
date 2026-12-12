// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    [AddComponentMenu("AGES/Navigation/Nav Area")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed class NavArea : NavVolume
    {
        [Tooltip("0 not walkable, 1 default, 2..63 the project's area table.")]
        [Range(0, 63)] public int area = 1;

        public override int AreaId => area;
    }
}
