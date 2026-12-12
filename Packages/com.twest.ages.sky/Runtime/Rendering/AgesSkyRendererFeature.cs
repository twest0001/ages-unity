// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky.Components;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Rendering
{
    /// <summary>Draws the scene's AGES sky, fog and aerial perspective in URP (RenderGraph).</summary>
    [DisallowMultipleRendererFeature("AGES Sky")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyRendererFeature.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed class AgesSkyRendererFeature : ScriptableRendererFeature
    {
        public SkyShaderSet shaders = new SkyShaderSet();

        AgesSkyRenderPass _pass;
        AgesSkyCloudShadowPass _shadowPass;

        public override void Create()
        {
#if UNITY_EDITOR
            if (shaders.Assign()) UnityEditor.EditorUtility.SetDirty(this);
#endif
            _pass?.Dispose();
            _pass = shaders.IsComplete ? new AgesSkyRenderPass(shaders) : null;
            _shadowPass = _pass != null ? new AgesSkyCloudShadowPass(_pass) : null;
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var env = AgesSkyEnvironment.Active;
            var camera = renderingData.cameraData.camera;
            if (_pass == null || env == null || !env.IsReady || camera.cameraType == CameraType.Preview ||
                !SystemInfo.supportsComputeShaders)
            {
                AgesSkyRenderPass.ClearGlobals();
                return;
            }
            _pass.ConfigureInput(ScriptableRenderPassInput.Depth);
            // Cloud shadows come first: opaque surfaces read them from the sun's cookie.
            renderer.EnqueuePass(_shadowPass);
            renderer.EnqueuePass(_pass);
        }

        protected override void Dispose(bool disposing)
        {
            _pass?.Dispose();
            _pass = null;
        }
    }
}
