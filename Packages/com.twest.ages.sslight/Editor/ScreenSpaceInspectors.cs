// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.ScreenSpace.Editor
{
    /// <summary>Marks a light as a contact-shadow caster; checks that the light can cast shadows at all.</summary>
    [CustomEditor(typeof(AgesContactShadowLight)), CanEditMultipleObjects]
    public sealed class AgesContactShadowLightInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesContactShadowLight)target;
            var light = c.GetComponent<Light>();
            if (!light) yield break;
            if (light.type == LightType.Rectangle || light.type == LightType.Disc)
                yield return AgesIssue.Warning("Area lights do not cast realtime shadows, so contact shadows have nothing to add: use a spot, point or directional light for contact shadows.", c);
            if (light.shadows == LightShadows.None)
                yield return AgesIssue.Info("The light has shadows off. Contact shadows still apply, but shadow-map shadows do not.", c)
                    .WithFix("Soft shadows", () => AgesUndo.Modify(light, "Enable soft shadows", () => light.shadows = LightShadows.Soft));
        }
    }

    /// <summary>One subsurface scattering profile, in the units of the library (centimetres).</summary>
    [CustomEditor(typeof(AgesSubsurfaceProfile)), CanEditMultipleObjects]
    public sealed class AgesSubsurfaceProfileInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var mode = new AgesSection("Colour", "ages.sslight.profile.colour");
            foreach (string f in new[] { "burley", "useMeanFreePath", "surfaceAlbedo", "meanFreePathColor", "meanFreePathDistanceCm",
                                         "subsurfaceColor", "falloffColor", "boundaryColorBleed", "transmissionTint", "tint" })
                mode.Add(Field(f));
            body.Add(mode);
            var scale = new AgesSection("Scale and lobes", "ages.sslight.profile.scale");
            foreach (string f in new[] { "worldUnitScale", "scatterRadiusCm", "extinctionScale", "normalScale", "scatteringDistribution",
                                         "indexOfRefraction", "roughness0", "roughness1", "lobeMix" })
                scale.Add(Field(f));
            body.Add(scale);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (AgesSubsurfaceProfile)target;
            if (p.useMeanFreePath && !p.burley)
                yield return AgesIssue.Info("Mean free path colors are used by the Burley model; the separable model reads the subsurface and falloff colors.", p).At("useMeanFreePath");
            if (p.roughness1 < p.roughness0)
                yield return AgesIssue.Info("Second lobe roughness is below the first; the lobes are usually ordered tight to wide.", p).At("roughness1");
        }
    }
}

namespace Ages.ScreenSpace.Editor
{
    /// <summary>Applies a subsurface profile to a renderer.</summary>
    [CustomEditor(typeof(AgesSubsurface)), CanEditMultipleObjects]
    public sealed class AgesSubsurfaceInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (AgesSubsurface)target;
            if (!s.profile) yield return AgesIssue.Error("No subsurface profile assigned.", s).WithAssignOrCreateAsset<AgesSubsurfaceProfile>(s, "profile");
        }
    }

    /// <summary>The URP renderer feature for screen-space ambient occlusion, shadows, reflections and subsurface scattering.</summary>
    [CustomEditor(typeof(AgesScreenSpaceRendererFeature))]
    public sealed class AgesScreenSpaceRendererFeatureInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesScreenSpaceRendererFeature)target;
            if (!f.hzb || !f.ao || !f.shadows) yield return AgesIssue.Error("A compute shader is not assigned (hzb, ao or shadows).", f)
                .WithFix("Assign from package", () => AgesUndo.Modify(f, "Assign shaders", f.AssignShaders));
            if (!f.surface) yield return AgesIssue.Warning("No surface shader assigned.", f).At("surface")
                .WithFix("Assign from package", () => AgesUndo.Modify(f, "Assign shaders", f.AssignShaders));
        }
    }
}
