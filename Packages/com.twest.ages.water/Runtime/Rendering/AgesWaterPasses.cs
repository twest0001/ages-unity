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
        public static readonly int Source = Shader.PropertyToID("_AgesWaterSource");
        public static readonly int UnderwaterParams = Shader.PropertyToID("_AgesWaterUnderwaterParams");
        public static readonly int Looks = Shader.PropertyToID("_AgesWaterLooks");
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
            block.SetBuffer(WaterIds.Looks, surface.LookBuffer);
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
        readonly Vector4[] m_Look = new Vector4[AgesWaterLook.Stride];
        float m_SurfaceHeight;

        class PassData
        {
            public Material material;
            public MaterialPropertyBlock block;
            public TextureHandle source;
            public AgesWaterMaterialProfile profile;
            public Vector4 scattering, absorption;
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
            AgesWaterVolume volume = null;
            foreach (var v in AgesWaterVolume.Active)
                if (v != null && v.Body.id == sample.body.id) { volume = v; break; }
            m_Profile = surface.ProfileOf(volume);
            AgesWaterLook.Pack(m_Profile, volume != null ? volume.lookOverrides : AgesWaterLookOverrides.None, m_Look, 0);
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
            data.scattering = m_Look[0];
            data.absorption = m_Look[1];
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
                d.block.SetVector(WaterIds.Scattering, d.scattering);
                d.block.SetVector(WaterIds.Absorption, d.absorption);
                d.block.SetVector(WaterIds.UnderwaterParams, new Vector4(d.surfaceHeight, d.profile.underwaterVisibility, 0, 0));
                context.cmd.DrawProcedural(Matrix4x4.identity, d.material, 0, MeshTopology.Triangles, 3, 1, d.block);
            });
        }
    }
}
