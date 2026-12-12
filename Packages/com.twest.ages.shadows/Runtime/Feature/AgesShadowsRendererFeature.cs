// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.RenderGraphModule.Util;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows
{
    /// <summary>
    /// Virtual shadow maps for the lights that carry an <see cref="AgesShadowLight"/>,
    /// rendered per camera. The main directional light's result goes to URP as the
    /// screen-space main-light shadow; up to four spot and point lights go into a
    /// mask that AgesShadowsLocal.hlsl reads.
    /// </summary>
    [DisallowMultipleRendererFeature("AGES Virtual Shadow Maps")]
    [Icon("Packages/com.twest.ages.shadows/Editor/Icons/AgesShadowSettings.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesShadowsRendererFeature : ScriptableRendererFeature
    {
        [Tooltip("Virtual shadow map settings (defaults when empty).")]
        public AgesShadowSettings settings;

#if UNITY_EDITOR
        // Keeps the variant through shader prefiltering; AgesShadowsBuildVariants does the same for URP's stripper.
        [UnityEditor.ShaderKeywordFilter.SelectIf(true, keywordNames: "_MAIN_LIGHT_SHADOWS_SCREEN")]
        const bool k_KeepScreenShadowVariant = true;
#endif

        sealed class ShadowPass : ScriptableRenderPass
        {
            public AgesShadowSettings Settings;
            public AgesShadowLight Sun; // null: no virtual shadow for the main light
            public readonly List<AgesShadowLight> Locals = new List<AgesShadowLight>();
            public AgesShadowWorld World;
            public bool Bound;

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                Bound = false;
                var camera = frame.Get<UniversalCameraData>();
                var resources = frame.Get<UniversalResourceData>();
                var texture = AgesScreenShadow.CreateTexture(rg, camera);
                var view = Settings != null ? Settings.debugView : AgesShadowDebugView.Off;
                if (DebugViewOverride.HasValue) view = DebugViewOverride.Value;
                var driver = World.Driver;
                if (Sun == null && Locals.Count == 0)
                {
                    driver.ClearLocalLights(rg);
                    return;
                }
                driver.DebugView = PipelineView(view);
                var picture = driver.DebugView.HasValue ? CreateDebugTexture(rg, camera) : TextureHandle.nullHandle;
                driver.DebugOutput = picture;
                bool projected = false;
                try
                {
                    projected = driver.Run(rg, camera, resources, Settings, Sun, Locals, texture);
                }
                catch (Exception e)
                {
                    Debug.LogException(e);
                }
                if (driver.LastDebugDrawn) ShownDebug = picture;
                if (view == AgesShadowDebugView.LocalShadows) ShownLocal = driver.LocalMask;
                if (view == AgesShadowDebugView.TestPattern)
                {
                    AgesScreenShadow.RecordTestPattern(rg, texture, camera);
                    projected = true;
                }
                AgesShadowStarve.Set(camera.camera, projected);
                string hidden = projected && Sun != null ? AgesShadowSunReach.WhyHidden(Sun.Light, camera.camera) : null;
                AgesShadowStatus.Set(camera.camera,
                    !projected ? AgesShadowCameraState.NotProjected : hidden != null ? AgesShadowCameraState.Hidden : AgesShadowCameraState.Applied,
                    !projected ? "no virtual shadow map was projected for this camera yet (the lights may be out of range or the pages are still loading)" : hidden ?? "");
                if (!projected) return;
                AgesScreenShadow.RecordBind(rg, texture);
                Bound = true;
                if (view == AgesShadowDebugView.ShadowMask) ShownMask = texture;
            }

            public TextureHandle ShownMask, ShownDebug, ShownLocal;

            static Gpu.AgesVsmDebugView? PipelineView(AgesShadowDebugView view) => view switch
            {
                AgesShadowDebugView.ClipmapLevel => Gpu.AgesVsmDebugView.ClipmapLevel,
                AgesShadowDebugView.VirtualPage => Gpu.AgesVsmDebugView.VirtualPage,
                AgesShadowDebugView.CachedPages => Gpu.AgesVsmDebugView.CachedPage,
                AgesShadowDebugView.DirtyPages => Gpu.AgesVsmDebugView.DirtyPage,
                AgesShadowDebugView.InvalidatedPages => Gpu.AgesVsmDebugView.InvalidatedPage,
                AgesShadowDebugView.MergedPages => Gpu.AgesVsmDebugView.MergedPage,
                AgesShadowDebugView.StaticDynamic => Gpu.AgesVsmDebugView.StaticDynamic,
                AgesShadowDebugView.PageAge => Gpu.AgesVsmDebugView.PageAge,
                AgesShadowDebugView.ClipmapSpace => Gpu.AgesVsmDebugView.ClipmapVirtualSpace,
                AgesShadowDebugView.PhysicalPool => Gpu.AgesVsmDebugView.PhysicalPool,
                _ => null,
            };

            static TextureHandle CreateDebugTexture(RenderGraph rg, UniversalCameraData camera) =>
                rg.CreateTexture(new TextureDesc(camera.cameraTargetDescriptor.width, camera.cameraTargetDescriptor.height)
                {
                    format = UnityEngine.Experimental.Rendering.GraphicsFormat.R8G8B8A8_UNorm,
                    enableRandomWrite = true,
                    clearBuffer = true,
                    clearColor = Color.clear,
                    name = "_AgesVsmDebugView",
                    filterMode = FilterMode.Point,
                });
        }

        sealed class RestorePass : ScriptableRenderPass
        {
            public ShadowPass Source;

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                if (Source.Bound) AgesScreenShadow.RecordRestore(rg, frame.Get<UniversalShadowData>());
            }
        }

        sealed class MaskViewPass : ScriptableRenderPass
        {
            public ShadowPass Source;
            public Material Material;

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                var resources = frame.Get<UniversalResourceData>();
                if (Source.Bound && Source.ShownMask.IsValid()) Blit(rg, Source.ShownMask, resources, 0);
                if (Source.ShownDebug.IsValid()) Blit(rg, Source.ShownDebug, resources, 1); // blended by coverage
                if (Source.ShownLocal.IsValid()) Blit(rg, Source.ShownLocal, resources, 2);
                Source.ShownMask = Source.ShownDebug = Source.ShownLocal = TextureHandle.nullHandle;
            }

            void Blit(RenderGraph rg, TextureHandle source, UniversalResourceData resources, int pass) =>
                rg.AddBlitPass(new RenderGraphUtils.BlitMaterialParameters(source, resources.activeColorTexture, Material, pass),
                               passName: "AGES Shadows Debug View");
        }

        /// <summary>Overrides the settings' debug view (editor overlay; not saved).</summary>
        public static AgesShadowDebugView? DebugViewOverride { get; set; }

        ShadowPass _pass;
        RestorePass _restore;
        MaskViewPass _mask;
        Material _maskMaterial;

        public override void Create()
        {
            // After the G-buffer: deferred rendering has no depth or normals before it (the depth texture is copied
            // once the G-buffer is written), and forward rendering still gets its depth-normals prepass for this input.
            _pass = new ShadowPass { renderPassEvent = RenderPassEvent.AfterRenderingPrePasses + 1 };
            _restore = new RestorePass { renderPassEvent = RenderPassEvent.BeforeRenderingTransparents, Source = _pass };
            var shader = Shader.Find("Hidden/AGES/Shadows/MaskView");
            _maskMaterial = shader != null ? CoreUtils.CreateEngineMaterial(shader) : null;
            _mask = new MaskViewPass { renderPassEvent = RenderPassEvent.AfterRenderingPostProcessing, Source = _pass, Material = _maskMaterial };
            AgesShadowStarve.Hook();
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var cameraData = renderingData.cameraData;
            var camera = cameraData.camera;
            // Previews and reflection probes keep URP shadows.
            if (cameraData.cameraType == CameraType.Preview || cameraData.cameraType == CameraType.Reflection ||
                cameraData.renderType != CameraRenderType.Base)
            {
                AgesShadowStatus.Set(camera, AgesShadowCameraState.Skipped, cameraData.renderType != CameraRenderType.Base
                    ? "overlay cameras are drawn by the base camera of their stack" : $"{cameraData.cameraType} cameras keep URP shadows");
                return;
            }

            var sun = MainLight(renderingData);
            GatherLocalLights(renderingData, camera, _pass.Locals);
            bool any = sun != null || _pass.Locals.Count > 0;
            // A world that exists still has to clear what the last camera told the shaders.
            var world = !AgesGraphics.CanRun("Shadows") ? null : any ? AgesShadowWorld.GetOrCreate() : AgesShadowWorld.Active;
            if (world == null || !any) AgesShadowStarve.Set(camera, false);
            if (world == null)
            {
                AgesShadowStatus.Set(camera, AgesShadowCameraState.NotProjected, AgesGraphics.UnsupportedMessage("Shadows"));
                return;
            }
            if (!any)
                AgesShadowStatus.Set(camera, AgesShadowCameraState.NotProjected, WhyNoSun(renderingData));
            _pass.Settings = settings;
            _pass.Sun = sun;
            _pass.World = world;
            _pass.Bound = false;
            _pass.ShownMask = _pass.ShownDebug = _pass.ShownLocal = TextureHandle.nullHandle; // handles last one render graph
            _pass.ConfigureInput(ScriptableRenderPassInput.Depth | ScriptableRenderPassInput.Normal);
            renderer.EnqueuePass(_pass);
            renderer.EnqueuePass(_restore);
            if (_maskMaterial != null) renderer.EnqueuePass(_mask);
        }

        static AgesShadowLight MainLight(in RenderingData renderingData)
        {
            int index = renderingData.lightData.mainLightIndex;
            if (index < 0) return null;
            var light = renderingData.lightData.visibleLights[index].light;
            return light != null && light.TryGetComponent<AgesShadowLight>(out var c) && c.Casts && !c.IsLocal ? c : null;
        }

        // Why the main light gets no virtual shadow map, in plain words.
        static string WhyNoSun(in RenderingData renderingData)
        {
            int index = renderingData.lightData.mainLightIndex;
            var light = index >= 0 ? renderingData.lightData.visibleLights[index].light : null;
            if (light == null)
            {
                // URP leaves a directional light with intensity 0 out of the frame altogether.
                foreach (var c0 in AgesShadowLight.All)
                    if (c0 != null && c0.isActiveAndEnabled && !c0.IsLocal && c0.Light.isActiveAndEnabled && c0.Light.intensity <= 0)
                        return $"the light '{c0.Light.name}' has intensity 0, so it lights nothing and casts no visible shadow";
                return "the scene has no main (directional) light in view";
            }
            if (!light.TryGetComponent<AgesShadowLight>(out var c))
                return $"the main light '{light.name}' has no Shadow Light component (and no spot or point light has one), so URP shadows are used";
            if (!c.isActiveAndEnabled) return $"the Shadow Light component on '{light.name}' is turned off";
            if (light.shadows == LightShadows.None) return $"the main light '{light.name}' has Shadow Type set to No Shadows";
            if (light.shadowStrength <= 0) return $"the main light '{light.name}' has Shadow Strength 0";
            return $"the main light '{light.name}' casts no virtual shadow";
        }

        readonly List<(float size, AgesShadowLight light)> _candidates = new List<(float, AgesShadowLight)>();

        // The spot and point lights URP kept for this camera; the largest on screen when over four.
        void GatherLocalLights(in RenderingData renderingData, Camera camera, List<AgesShadowLight> into)
        {
            into.Clear();
            _candidates.Clear();
            var visible = renderingData.lightData.visibleLights;
            for (int i = 0; i < visible.Length; i++)
            {
                var light = visible[i].light;
                if (light == null || !light.TryGetComponent<AgesShadowLight>(out var c) || !c.Casts || !c.IsLocal) continue;
                float distance = Vector3.Distance(camera.transform.position, light.transform.position);
                _candidates.Add((light.range / Mathf.Max(distance, 0.01f), c));
            }
            _candidates.Sort((a, b) => b.size.CompareTo(a.size));
            for (int i = 0; i < _candidates.Count && i < Gpu.AgesVsmLocalLight.MaxProjected; i++) into.Add(_candidates[i].light);
        }

        protected override void Dispose(bool disposing)
        {
            CoreUtils.Destroy(_maskMaterial);
            _maskMaterial = null;
            AgesShadowStarve.Unhook();
            AgesShadowWorld.Shutdown();
        }
    }
}
