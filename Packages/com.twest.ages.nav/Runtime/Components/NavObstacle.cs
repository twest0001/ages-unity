// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>
    /// Cuts a hole in the navmesh. In Play Mode, with a surface set, it rebuilds the
    /// tiles it leaves and enters.
    /// </summary>
    [AddComponentMenu("AGES/Navigation/Nav Obstacle")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed class NavObstacle : NavVolume
    {
        public NavSurface surface;
        [Min(0.01f)] public float moveThreshold = 0.25f;

        Bounds _built;

        public override int AreaId => 0;

        void OnEnable()
        {
            _built = WorldBounds;
            if (Application.isPlaying && surface != null) surface.MarkDirty(_built);
        }

        void OnDisable()
        {
            if (Application.isPlaying && surface != null && surface.isActiveAndEnabled) surface.MarkDirty(_built);
        }

        void Update()
        {
            if (!Application.isPlaying || surface == null) return;
            var now = WorldBounds;
            if ((now.center - _built.center).magnitude < moveThreshold) return;
            surface.MarkDirty(_built);
            surface.MarkDirty(now);
            _built = now;
        }
    }
}
