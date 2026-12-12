// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Player builds need URP's screen-space shadow variants, which carry the virtual
// shadow map result. Two things remove them: shader prefiltering (answered by the
// attribute on AgesShadowsRendererFeature) and URP's stripper, which keeps them
// only for its own Screen Space Shadows feature. It can't be told about another
// one, so this marks that support in the stripper's feature list before it runs.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;
using UnityEditor.Build;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a build never spans a Play session
    sealed class AgesShadowsBuildVariants : IPreprocessShaders
    {
        /// <summary>Tests turn it off to see that it is what keeps the variants.</summary>
        internal static bool Disabled { get; set; }

        bool? _inUse; // one instance per build
        bool _failed;

        // URP gathers its features at -100 and may gather again; the stripping runs at 0.
        public int callbackOrder => -50;

        public void OnProcessShader(Shader shader, ShaderSnippetData snippet, IList<ShaderCompilerData> data)
        {
            if (Disabled || _failed || !(_inUse ??= InUse())) return;
            try { MarkScreenShadowsSupported(); }
            catch (Exception e)
            {
                _failed = true;
                Debug.LogError("Virtual shadow maps: player shaders may lack the screen-space shadow variant with this URP version. " +
                               $"Add URP's Screen Space Shadows feature to the renderer as a workaround. ({e.Message})");
            }
        }

        // Any pipeline the build can use has our renderer feature switched on.
        static bool InUse()
        {
            var assets = new HashSet<RenderPipelineAsset> { GraphicsSettings.defaultRenderPipeline, QualitySettings.renderPipeline };
            for (int i = 0; i < QualitySettings.count; i++) assets.Add(QualitySettings.GetRenderPipelineAssetAt(i));
            foreach (var asset in assets)
            {
                if (asset is not UniversalRenderPipelineAsset urp) continue;
                foreach (var data in urp.rendererDataList)
                {
                    var feature = AgesShadowsSetup.FindFeature(data);
                    if (feature != null && feature.isActive) return true;
                }
            }
            return false;
        }

        static void MarkScreenShadowsSupported()
        {
            var type = Type.GetType("UnityEditor.Rendering.Universal.ShaderBuildPreprocessor, Unity.RenderPipelines.Universal.Editor", true);
            var property = type.GetProperty("supportedFeaturesList", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static)
                           ?? throw new MissingMemberException(type.Name, "supportedFeaturesList");
            var list = (IList)property.GetValue(null);
            var features = list.GetType().GetGenericArguments()[0];
            long bit = Convert.ToInt64(Enum.Parse(features, "ScreenSpaceShadows"));
            for (int i = 0; i < list.Count; i++) list[i] = Enum.ToObject(features, Convert.ToInt64(list[i]) | bit);
        }
    }
}
