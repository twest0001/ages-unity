// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.ScreenSpace
{
    internal sealed class AgesScreenSpacePrePass : ScriptableRenderPass
    {
        static readonly ShaderTagId[] s_Opaque =
            { new ShaderTagId("UniversalForward"), new ShaderTagId("UniversalForwardOnly"), new ShaderTagId("SRPDefaultUnlit") };
        readonly AgesScreenSpaceRenderer _renderer;

        class Data
        {
            public AgesScreenSpaceRenderer renderer;
            public AgesScreenSpaceView view;
            public RendererListHandle opaques;
            public Matrix4x4 worldToCamera, clipToWorld;
        }

        public AgesScreenSpacePrePass(AgesScreenSpaceRenderer renderer)
        {
            _renderer = renderer;
            requiresIntermediateTexture = true;
        }

        public override void RecordRenderGraph(RenderGraph graph, ContextContainer frame)
        {
            var camera = frame.Get<UniversalCameraData>();
            var rendering = frame.Get<UniversalRenderingData>();
            var lights = frame.Get<UniversalLightData>();
            var resources = frame.Get<UniversalResourceData>();
            var target = camera.cameraTargetDescriptor;
            var worldToCamera = camera.GetViewMatrix();
            var view = _renderer.Prepare(camera.camera, worldToCamera, camera.GetProjectionMatrix(), target.width,
                                         target.height, target.graphicsFormat);

            using var builder = graph.AddUnsafePass<Data>("AGES Screen Space: before opaques", out var data);
            data.renderer = _renderer;
            data.view = view;
            data.worldToCamera = worldToCamera;
            data.clipToWorld = (GL.GetGPUProjectionMatrix(camera.GetProjectionMatrix(), true) * worldToCamera).inverse;
            var drawing = RenderingUtils.CreateDrawingSettings(new System.Collections.Generic.List<ShaderTagId>(s_Opaque),
                rendering, camera, lights, camera.defaultOpaqueSortFlags);
            drawing.overrideShader = _renderer.SurfaceShader;
            drawing.overrideShaderPassIndex = 0;
            drawing.perObjectData |= PerObjectData.ReflectionProbes | PerObjectData.ReflectionProbeData;
            data.opaques = graph.CreateRendererList(new RendererListParams(rendering.cullResults, drawing,
                new FilteringSettings(RenderQueueRange.opaque)));
            builder.UseRendererList(data.opaques);
            if (resources.mainShadowsTexture.IsValid()) builder.UseTexture(resources.mainShadowsTexture);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (Data d, UnsafeGraphContext context) =>
            {
                var cmd = CommandBufferHelpers.GetNativeCommandBuffer(context.cmd);
                var v = d.view;
                uint passes = v.output.passes;
                d.renderer.Surface(cmd, v, d.opaques, d.worldToCamera);
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_HZB) != 0) d.renderer.BuildHzb(cmd, v);
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_AO) != 0) d.renderer.AmbientOcclusion(cmd, v);
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_SHADOW_BEND) != 0) d.renderer.SunShadows(cmd, v, d.clipToWorld);
            });
        }
    }

    internal sealed class AgesScreenSpacePostPass : ScriptableRenderPass
    {
        readonly AgesScreenSpaceRenderer _renderer;

        class Data
        {
            public AgesScreenSpaceRenderer renderer;
            public AgesScreenSpaceView view;
            public RendererListHandle diffuse;
            public TextureHandle color;
            public bool cascades;
            public Matrix4x4 viewMatrix, projection;
        }

        public AgesScreenSpacePostPass(AgesScreenSpaceRenderer renderer)
        {
            _renderer = renderer;
            requiresIntermediateTexture = true;
        }

        public override void RecordRenderGraph(RenderGraph graph, ContextContainer frame)
        {
            var camera = frame.Get<UniversalCameraData>();
            var rendering = frame.Get<UniversalRenderingData>();
            var lights = frame.Get<UniversalLightData>();
            var resources = frame.Get<UniversalResourceData>();
            var shadows = frame.Get<UniversalShadowData>();
            var view = _renderer.Find(camera.camera);
            if (view == null) return;

            using var builder = graph.AddUnsafePass<Data>("AGES Screen Space: after opaques", out var data);
            data.renderer = _renderer;
            data.view = view;
            data.viewMatrix = camera.GetViewMatrix();
            data.projection = camera.GetProjectionMatrix();
            data.color = resources.activeColorTexture;
            data.cascades = shadows.mainLightShadowCascadesCount > 1;
            var drawing = RenderingUtils.CreateDrawingSettings(new ShaderTagId("AgesSssDiffuse"), rendering, camera, lights,
                camera.defaultOpaqueSortFlags);
            data.diffuse = graph.CreateRendererList(new RendererListParams(rendering.cullResults, drawing,
                new FilteringSettings(RenderQueueRange.opaque)));
            builder.UseRendererList(data.diffuse);
            builder.UseTexture(data.color, AccessFlags.ReadWrite);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (Data d, UnsafeGraphContext context) =>
            {
                var cmd = CommandBufferHelpers.GetNativeCommandBuffer(context.cmd);
                var v = d.view;
                uint passes = v.output.passes;
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_SSS) != 0 && v.profiles)
                    d.renderer.Subsurface(cmd, v, d.diffuse, d.color);
                d.renderer.Reflections(cmd, v, d.color);
                // Put back what other cameras and passes expect.
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_AO) != 0) cmd.DisableShaderKeyword("_SCREEN_SPACE_OCCLUSION");
                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_SHADOW_BEND) != 0)
                {
                    cmd.DisableShaderKeyword("_MAIN_LIGHT_SHADOWS_SCREEN");
                    cmd.EnableShaderKeyword(d.cascades ? "_MAIN_LIGHT_SHADOWS_CASCADE" : "_MAIN_LIGHT_SHADOWS");
                }
                // The blits above replaced the camera matrices.
                cmd.SetViewProjectionMatrices(d.viewMatrix, d.projection);
                CoreUtils.SetRenderTarget(cmd, d.color);
            });
        }
    }
}
