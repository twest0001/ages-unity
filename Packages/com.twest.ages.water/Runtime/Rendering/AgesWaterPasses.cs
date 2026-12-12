// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.RenderGraphModule.Util;
using UnityEngine.Rendering.Universal;

namespace Ages.Water
{
    static class WaterIds
    {
        public static readonly int Tiles = Shader.PropertyToID("_AgesWaterTiles");
        public static readonly int Waves = Shader.PropertyToID("_AgesWaterWaves");
        public static readonly int Bodies = Shader.PropertyToID("_AgesWaterBodies");
        public static readonly int Info = Shader.PropertyToID("_AgesWaterInfo");
        public static readonly int InfoRect = Shader.PropertyToID("_AgesWaterInfoRect");
        public static readonly int Cells = Shader.PropertyToID("_AgesWaterCells");
        public static readonly int TileOffset = Shader.PropertyToID("_AgesWaterTileOffset");
        public static readonly int Time = Shader.PropertyToID("_AgesWaterTime");
        public static readonly int Scattering = Shader.PropertyToID("_AgesWaterScattering");
        public static readonly int Absorption = Shader.PropertyToID("_AgesWaterAbsorption");
        public static readonly int BehindScale = Shader.PropertyToID("_AgesWaterBehindScale");
        public static readonly int FoamColor = Shader.PropertyToID("_AgesWaterFoamColor");
        public static readonly int Params0 = Shader.PropertyToID("_AgesWaterParams0");
        public static readonly int Params1 = Shader.PropertyToID("_AgesWaterParams1");
        public static readonly int Params2 = Shader.PropertyToID("_AgesWaterParams2");
        public static readonly int Source = Shader.PropertyToID("_AgesWaterSource");
        public static readonly int UnderwaterParams = Shader.PropertyToID("_AgesWaterUnderwaterParams");

        public static void SetLook(MaterialPropertyBlock block, AgesWaterMaterialProfile p)
        {
            block.SetVector(Scattering, p.scattering.linear);
            block.SetVector(Absorption, p.absorption.linear);
            block.SetVector(BehindScale, p.colorScaleBehind.linear);
            block.SetVector(FoamColor, p.foamColor.linear);
            block.SetVector(Params0, new Vector4(p.phase, p.refraction, p.roughness, p.rippleStrength));
            block.SetVector(Params1, new Vector4(p.foamDepth, p.foamWaveHeight, p.rippleScale, p.rippleSpeed));
            block.SetVector(Params2, new Vector4(p.indexOfRefraction, 0, 0, 0));
        }
    }

    /// <summary>Draws the water tiles after the opaque objects and the camera copies.</summary>
    sealed class AgesWaterSurfacePass : ScriptableRenderPass
    {
        readonly Material m_Material;
        readonly MaterialPropertyBlock m_Block = new MaterialPropertyBlock();
        AgesWaterSurface m_Surface;
        AgesWaterSurface.CameraFrame m_Frame;

        class PassData
        {
            public Material material;
            public MaterialPropertyBlock block;
            public AgesWaterSurface surface;
            public AgesWaterSurface.CameraFrame frame;
            public float time;
        }

        public AgesWaterSurfacePass(Material material)
        {
            m_Material = material;
            renderPassEvent = RenderPassEvent.BeforeRenderingTransparents;
            profilingSampler = new ProfilingSampler("AGES Water");
            ConfigureInput(ScriptableRenderPassInput.Depth | ScriptableRenderPassInput.Color);
        }

        public void Setup(AgesWaterSurface surface, AgesWaterSurface.CameraFrame frame, Camera camera)
        {
            m_Surface = surface;
            m_Frame = frame;
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var resources = frameData.Get<UniversalResourceData>();
            if (m_Surface == null || m_Frame == null || m_Frame.tiles == null || !resources.cameraDepthTexture.IsValid()) return;

            using var builder = renderGraph.AddRasterRenderPass<PassData>("AGES Water", out var data);
            data.material = m_Material;
            data.block = m_Block;
            data.surface = m_Surface;
            data.frame = m_Frame;
            data.time = Time.time;
            builder.SetRenderAttachment(resources.activeColorTexture, 0);
            builder.SetRenderAttachmentDepth(resources.activeDepthTexture, AccessFlags.ReadWrite);
            builder.UseTexture(resources.cameraDepthTexture);
            if (resources.cameraOpaqueTexture.IsValid()) builder.UseTexture(resources.cameraOpaqueTexture);
            if (resources.mainShadowsTexture.IsValid()) builder.UseTexture(resources.mainShadowsTexture);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, RasterGraphContext context) => Execute(d, context.cmd));
        }

        static void Execute(PassData d, RasterCommandBuffer cmd)
        {
            var block = d.block;
            var surface = d.surface;
            var frame = d.frame;
            block.Clear();
            block.SetBuffer(WaterIds.Tiles, frame.tiles);
            block.SetBuffer(WaterIds.Waves, surface.WaveBuffer);
            block.SetBuffer(WaterIds.Bodies, surface.BodyBuffer);
            block.SetTexture(WaterIds.Info, surface.Info);
            block.SetVector(WaterIds.InfoRect, surface.InfoRect);
            block.SetFloat(WaterIds.Time, d.time);
            WaterIds.SetLook(block, surface.EffectiveProfile);
            for (int density = 0; density < frame.densityCount.Length; ++density)
            {
                int count = frame.densityCount[density];
                if (count == 0) continue;
                block.SetFloat(WaterIds.Cells, WaterTileMeshes.CellsFor(density));
                block.SetFloat(WaterIds.TileOffset, frame.densityFirst[density]);
                cmd.DrawMeshInstancedProcedural(WaterTileMeshes.Get(density), 0, d.material, 0, count, block);
            }
        }
    }

    /// <summary>When the camera is under the surface, everything in the frame is seen through the water.</summary>
    sealed class AgesWaterUnderwaterPass : ScriptableRenderPass
    {
        readonly Material m_Material;
        readonly MaterialPropertyBlock m_Block = new MaterialPropertyBlock();
        AgesWaterMaterialProfile m_Profile;
        float m_SurfaceHeight;

        class PassData
        {
            public Material material;
            public MaterialPropertyBlock block;
            public TextureHandle source;
            public AgesWaterMaterialProfile profile;
            public float surfaceHeight;
        }

        public AgesWaterUnderwaterPass(Material material)
        {
            m_Material = material;
            renderPassEvent = RenderPassEvent.AfterRenderingTransparents;
            profilingSampler = new ProfilingSampler("AGES Water Underwater");
            ConfigureInput(ScriptableRenderPassInput.Depth);
        }

        /// <summary>True when the camera is below the water and the pass should run.</summary>
        public bool Setup(AgesWaterSurface surface, Camera camera)
        {
            var manager = AgesWaterManager.Instance;
            if (manager == null || !manager.TrySample(camera.transform.position, true, out var sample)) return false;
            if (sample.immersion <= 0f) return false;
            m_SurfaceHeight = camera.transform.position.y + sample.immersion;
            m_Profile = surface.EffectiveProfile;
            return true;
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var resources = frameData.Get<UniversalResourceData>();
            var cameraData = frameData.Get<UniversalCameraData>();
            if (m_Profile == null || !resources.cameraDepthTexture.IsValid()) return;

            var desc = cameraData.cameraTargetDescriptor;
            desc.msaaSamples = 1;
            desc.depthBufferBits = 0;
            var copy = UniversalRenderer.CreateRenderGraphTexture(renderGraph, desc, "_AgesWaterSource", false);
            renderGraph.AddCopyPass(resources.activeColorTexture, copy, "AGES Water Copy");

            using var builder = renderGraph.AddRasterRenderPass<PassData>("AGES Water Underwater", out var data);
            data.material = m_Material;
            data.block = m_Block;
            data.source = copy;
            data.profile = m_Profile;
            data.surfaceHeight = m_SurfaceHeight;
            builder.SetRenderAttachment(resources.activeColorTexture, 0);
            builder.UseTexture(copy);
            builder.UseTexture(resources.cameraDepthTexture);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, RasterGraphContext context) =>
            {
                d.block.Clear();
                d.block.SetTexture(WaterIds.Source, d.source);
                d.block.SetVector(WaterIds.Scattering, d.profile.scattering.linear);
                d.block.SetVector(WaterIds.Absorption, d.profile.absorption.linear);
                d.block.SetVector(WaterIds.UnderwaterParams, new Vector4(d.surfaceHeight, d.profile.underwaterVisibility, 0, 0));
                context.cmd.DrawProcedural(Matrix4x4.identity, d.material, 0, MeshTopology.Triangles, 3, 1, d.block);
            });
        }
    }
}
