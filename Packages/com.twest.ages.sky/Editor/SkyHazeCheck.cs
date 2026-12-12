// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>Finds out whether a height fog is too dense for the size of the scene it sits in, and fixes it.</summary>
    public static class SkyHazeCheck
    {
        /// <summary>Renderers wider than this are ground planes or sky domes and are left out of the scene's size.</summary>
        const float GroundPlaneM = 2000f;

        /// <summary>The scene's size in metres across, ignoring ground planes; 0 when it has no geometry.</summary>
        public static float SceneExtent()
        {
            bool any = false;
            var bounds = new Bounds();
            foreach (var r in Object.FindObjectsByType<Renderer>())
            {
                if (r is ParticleSystemRenderer || !r.enabled || !r.gameObject.activeInHierarchy) continue;
                var b = r.bounds;
                if (Mathf.Max(b.size.x, b.size.z) > GroundPlaneM) continue;
                if (!any) { bounds = b; any = true; }
                else bounds.Encapsulate(b);
            }
            if (!any) return 0f;
            return Mathf.Max(bounds.size.x, bounds.size.z);
        }

        /// <summary>The fog's issue with a one-click fix, or none when the haze suits the scene.</summary>
        public static IEnumerable<AgesIssue> For(AgesHeightFog fog)
        {
            if (fog == null || !fog.isActiveAndEnabled) yield break;
            float extent = SceneExtent();
            var camera = Camera.main;
            float height = camera != null ? camera.transform.position.y - fog.transform.position.y : 0f;
            if (!SkyHaze.TooDenseForScene(fog.settings, extent, height)) yield break;
            float reference = SkyHaze.ReferenceDistanceM(extent);
            float opacity = SkyHaze.OpacityAt(fog.settings, reference, height);
            yield return AgesIssue.Warning(
                $"This fog hides {opacity * 100f:0}% of the view at {reference:0} m in a scene about {extent:0} m across, so colors look washed out. " +
                $"The default for a scene this size is {SkyHaze.HumanScaleDensityPerM} per meter.", fog)
                .WithFix("Make crisp", () => Apply(fog));
        }

        /// <summary>Sets the density (and the second layer's) back to the gentle default as one Undo step.</summary>
        public static void Apply(AgesHeightFog fog)
        {
            Undo.RecordObject(fog, "Make fog crisp");
            fog.settings.densityPerM = SkyHaze.HumanScaleDensityPerM;
            fog.settings.secondDensityPerM = Mathf.Min(fog.settings.secondDensityPerM, SkyHaze.HumanScaleDensityPerM);
            fog.MarkDirty();
            EditorUtility.SetDirty(fog);
        }
    }
}
