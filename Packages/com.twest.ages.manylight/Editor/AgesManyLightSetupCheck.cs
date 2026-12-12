// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Project setup problems that would leave the many lights dark or missing.
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.ManyLight.Editor
{
    static class AgesManyLightSetupCheck
    {
        // A list, not an iterator: URP hands out its renderers as a span.
        public static List<AgesIssue> Issues()
        {
            var issues = new List<AgesIssue>();
            if (!(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset urp))
            {
                issues.Add(AgesIssue.Error("The active render pipeline is not URP. Assign a URP asset in Project Settings > Graphics."));
                return issues;
            }

            bool found = false, deferred = false;
            foreach (var data in urp.rendererDataList)
            {
                if (!(data is UniversalRendererData renderer)) continue;
                foreach (var feature in renderer.rendererFeatures)
                {
                    if (!(feature is AgesManyLightRendererFeature) || !feature.isActive) continue;
                    found = true;
                    deferred |= renderer.renderingMode == RenderingMode.Deferred ||
                                renderer.renderingMode == RenderingMode.DeferredPlus;
                    if (!deferred)
                        issues.Add(AgesIssue.Error("The renderer is not Deferred or Deferred+. Many Lights reads the G-buffer and does nothing otherwise.", renderer)
                            .WithFix("Switch to Deferred", () =>
                            {
                                var so = new SerializedObject(renderer);
                                so.FindProperty("m_RenderingMode").intValue = (int)RenderingMode.Deferred;
                                so.ApplyModifiedProperties();
                            }));
                }
            }
            if (!found)
                issues.Add(AgesIssue.Warning("No active AGES Many Lights feature on the URP renderers. Add it with Add Renderer Feature.", urp)
                    .WithFix("Add to default renderer", () => AgesFixes.AddRendererFeature(AgesFixes.DefaultRendererData(), typeof(AgesManyLightRendererFeature))));
            int unconverted = AgesLightConverter.Convertible().Count;
            if (unconverted > 0)
                issues.Add(AgesIssue.Info($"{unconverted} Unity point, spot or rectangle light{(unconverted == 1 ? "" : "s")} in the open scenes {(unconverted == 1 ? "is" : "are")} still lit the old way.")
                    .WithFix("Convert them", () => AgesLightConverter.ConvertOpenScenes()));
            if (!SystemInfo.supportsComputeShaders)
                issues.Add(AgesIssue.Error("This device has no compute shader support: use a graphics API with compute shaders (Vulkan, Direct3D 12 or Metal) in Player Settings."));
            if (!SystemInfo.supportsInlineRayTracing)
                issues.Add(AgesIssue.Info("No inline ray tracing here: shadows come from screen traces only, so occluders outside the screen do not shadow."));
            return issues;
        }
    }
}
