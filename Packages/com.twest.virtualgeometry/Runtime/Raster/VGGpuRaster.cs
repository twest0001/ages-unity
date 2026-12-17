// Raster backend: clears the visibility buffer, runs the compute and hardware rasterisers, then resolves into URP.
using System;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace VirtualGeometry.Raster
{
    /// <summary>Counts of the most recently read back frame (one or more frames old).</summary>
    public struct VGRasterStats
    {
        public uint SwClusters, HwClusters, SwTriangles, HwTriangles;
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class VGGpuRaster : IVGRasterBackend
    {
        public static VGRasterStats Stats { get; private set; }
        /// <summary>Vis buffer of the camera rendered last (validation and debugging).</summary>
        public static GraphicsBuffer LastVisBuffer { get; private set; }
        /// <summary>Optional base maps (sRGB albedo, alpha = coverage) indexed by VGMaterial.baseMapSlice (resolve colour; alpha
        /// test of VGMaterial.AlphaClip in every rasteriser and shadow caster). Give alpha maps coverage-preserving mips
        /// (TextureImporter.mipMapsPreserveCoverage, or <see cref="VGAlphaCoverage"/>), else far foliage thins out.</summary>
        public static Texture2DArray BaseMaps;
        /// <summary>Optional tangent-space normal maps (linear, Unity normal-map encoding) indexed by VGMaterial.normalMapSlice.</summary>
        public static Texture2DArray NormalMaps;
        /// <summary>Optional mask maps (linear: R metallic, G occlusion, A smoothness) indexed by VGMaterial.maskMapSlice.</summary>
        public static Texture2DArray MaskMaps;

        static readonly int ClearTarget = Shader.PropertyToID("_VGClearTarget");
        static readonly int StatsId = Shader.PropertyToID("_VGStats");
        static readonly int StatsArgsId = Shader.PropertyToID("_VGStatsArgs");
        static readonly int FrontSign = Shader.PropertyToID("_VGFrontSign");
        static readonly int DebugView = Shader.PropertyToID("_VGDebugView");
        static readonly int FlipY = Shader.PropertyToID("_VGFlipY");
        static readonly int AmbientSH = Shader.PropertyToID("_VGSH");
        static readonly int BaseMapsId = Shader.PropertyToID("_VGBaseMaps");
        static readonly int NormalMapsId = Shader.PropertyToID("_VGNormalMaps");
        static readonly int MaskMapsId = Shader.PropertyToID("_VGMaskMaps");

        static Texture2DArray s_FlatNormal, s_NeutralMask;

        // 1x1 linear stand-ins so the resolve's texture slots are always bound: flat normal; mask with metallic 0,
        // occlusion 1, smoothness 1.
        static Texture2DArray Solid(ref Texture2DArray t, Color32 c, string name)
        {
            if (t != null) return t;
            t = new Texture2DArray(1, 1, 1, TextureFormat.RGBA32, false, true) { hideFlags = HideFlags.HideAndDontSave, name = name };
            t.SetPixels32(new[] { c }, 0);
            t.Apply(false, true);
            return t;
        }
        static Texture2DArray NormalMapsOrFlat => NormalMaps != null ? NormalMaps : Solid(ref s_FlatNormal, new Color32(128, 128, 255, 255), "VG flat normal map");
        static Texture2DArray MaskMapsOrNeutral => MaskMaps != null ? MaskMaps : Solid(ref s_NeutralMask, new Color32(0, 255, 0, 255), "VG neutral mask map");

        static Texture2DArray s_WhiteMaps;
        /// <summary><see cref="BaseMaps"/>, or a 1x1 white array when none is set (no texture, nothing clipped).</summary>
        public static Texture2DArray BaseMapsOrWhite
        {
            get
            {
                if (BaseMaps != null) return BaseMaps;
                if (s_WhiteMaps == null)
                {
                    s_WhiteMaps = new Texture2DArray(1, 1, 1, TextureFormat.RGBA32, false) { name = "VG white base map", hideFlags = HideFlags.HideAndDontSave };
                    s_WhiteMaps.SetPixels32(new[] { new Color32(255, 255, 255, 255) }, 0);
                    s_WhiteMaps.Apply(false, true);
                }
                return s_WhiteMaps;
            }
        }

        sealed class ViewState : IDisposable
        {
            public readonly GraphicsBuffer Stats = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 4, 4);
            public readonly GraphicsBuffer StatsArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw, 3, 4);
            public bool Written;
            public void Dispose() { Stats.Release(); StatsArgs.Release(); }
        }

        sealed class PassData
        {
            public VGFrameContext Ctx;
            public VGPhase Phase;
            public ViewState State;
            public TextureHandle Color, Depth;
            public bool ColourDepth;
            public TextureHandle BaseMaps; // SW raster: alpha test
        }

        readonly ComputeShader m_Compute;
        readonly Material m_Hardware, m_Resolve;
        readonly MaterialPropertyBlock m_HardwareBlock = new MaterialPropertyBlock();
        readonly MaterialPropertyBlock m_ResolveBlock = new MaterialPropertyBlock();
        readonly MaterialPropertyBlock m_DepthBlock = new MaterialPropertyBlock();
        const int DepthPass = 1; // in VGResolve.shader
        const int DepthColorMaxPass = 2, DepthColorMinPass = 3; // colour-format depth textures: reversed-Z keeps the max, otherwise the min
        readonly Vector4[] m_SH = new Vector4[7];
        readonly int m_ClearKernel, m_RasterKernel, m_StatsArgsKernel, m_StatsKernel;
        RTHandle m_BaseMapsHandle; // BaseMapsOrWhite for the render graph (the compute pass binds it as a TextureHandle)
        Texture m_BaseMapsHandleSource;

        TextureHandle ImportBaseMaps(RenderGraph rg)
        {
            var maps = BaseMapsOrWhite;
            if (m_BaseMapsHandle == null || !ReferenceEquals(m_BaseMapsHandleSource, maps))
            {
                m_BaseMapsHandle?.Release();
                m_BaseMapsHandle = RTHandles.Alloc(maps);
                m_BaseMapsHandleSource = maps;
            }
            return rg.ImportTexture(m_BaseMapsHandle);
        }

        public bool IsSupported { get; }

        public VGGpuRaster()
        {
            m_Compute = Resources.Load<ComputeShader>("VirtualGeometry/Raster/VGRasterSW");
            var hw = Resources.Load<Shader>("VirtualGeometry/Raster/VGRasterHW");
            var resolve = Resources.Load<Shader>("VirtualGeometry/Raster/VGResolve");
            if (m_Compute == null || hw == null || resolve == null) return;
            m_RasterKernel = m_Compute.FindKernel("RasterSW");
            IsSupported = m_Compute.IsSupported(m_RasterKernel) && hw.isSupported && resolve.isSupported;
            if (!IsSupported) return;
            m_ClearKernel = m_Compute.FindKernel("Clear");
            m_StatsArgsKernel = m_Compute.FindKernel("StatsArgs");
            m_StatsKernel = m_Compute.FindKernel("StatsHW");
            m_Hardware = CoreUtils.CreateEngineMaterial(hw);
            m_Resolve = CoreUtils.CreateEngineMaterial(resolve);
        }

        static ViewState State(VGFrameContext ctx)
        {
            if (!(ctx.View.RasterState is ViewState s)) ctx.View.RasterState = s = new ViewState();
            return s;
        }

        // Sign of the pixel-space area of a front face. A Y-flipped GPU projection mirrors the image.
        static float Front(VGFrameContext ctx) => ctx.GpuProjection.m11 < 0 ? -1f : 1f;

        public void RecordClear(RenderGraph rg, VGFrameContext ctx)
        {
            var state = State(ctx);
            if (state.Written) ReadStats(state.Stats, ctx.View.Counters);
            state.Written = true;
            LastVisBuffer = ctx.View.VisBuffer;

            using var builder = rg.AddComputePass<PassData>("VG Clear", out var data);
            data.Ctx = ctx;
            data.State = state;
            builder.UseBuffer(ctx.VisBuffer, AccessFlags.WriteAll);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc((PassData d, ComputeGraphContext c) =>
            {
                var cmd = c.cmd;
                d.State.Stats.SetData(new uint[4]);
                d.Ctx.SetViewConstants(cmd, m_Compute);
                cmd.SetComputeBufferParam(m_Compute, m_ClearKernel, ClearTarget, d.Ctx.VisBuffer);
                cmd.DispatchCompute(m_Compute, m_ClearKernel, (d.Ctx.Width + 7) / 8, (d.Ctx.Height + 7) / 8, 1);
            });
        }

        static void ReadStats(GraphicsBuffer stats, GraphicsBuffer counters)
        {
            AsyncGPUReadback.Request(counters, r =>
            {
                if (r.hasError) return;
                var d = r.GetData<uint>();
                var s = Stats;
                s.SwClusters = d[VGConstants.CntSwTotal];
                s.HwClusters = d[VGConstants.CntHwTotal];
                Stats = s;
            });
            AsyncGPUReadback.Request(stats, r =>
            {
                if (r.hasError) return;
                var d = r.GetData<uint>();
                var s = Stats;
                s.SwTriangles = d[0];
                s.HwTriangles = d[1];
                Stats = s;
            });
        }

        public void RecordRaster(RenderGraph rg, VGFrameContext ctx, VGPhase phase)
        {
            var state = State(ctx);
            using (var builder = rg.AddComputePass<PassData>("VG Raster SW " + phase, out var data))
            {
                data.Ctx = ctx;
                data.State = state;
                UseSceneBuffers(builder, ctx);
                builder.UseBuffer(ctx.SwClusters, AccessFlags.Read);
                builder.UseBuffer(ctx.HwClusters, AccessFlags.Read);
                builder.UseBuffer(ctx.Counters, AccessFlags.Read);
                builder.UseBuffer(ctx.Args, AccessFlags.Read);
                builder.UseBuffer(ctx.VisBuffer, AccessFlags.ReadWrite);
                data.BaseMaps = ImportBaseMaps(rg);
                builder.UseTexture(data.BaseMaps, AccessFlags.Read);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc((PassData d, ComputeGraphContext c) => DispatchRaster(d, c.cmd));
            }
            VGPassMarks.Mark?.Invoke(rg, "VG raster SW " + (phase == VGPhase.Main ? "main" : "post"));

            using (var builder = rg.AddRasterRenderPass<PassData>("VG Raster HW " + phase, out var data))
            {
                data.Ctx = ctx;
                var dummy = rg.CreateTexture(new TextureDesc(ctx.Width, ctx.Height)
                {
                    name = "VG RasterTarget",
                    format = UnityEngine.Experimental.Rendering.GraphicsFormat.R8_UNorm,
                });
                builder.SetRenderAttachment(dummy, 0, AccessFlags.Write);
                builder.UseBufferRandomAccess(ctx.VisBuffer, 1, AccessFlags.ReadWrite);
                UseSceneBuffers(builder, ctx);
                builder.UseBuffer(ctx.HwClusters, AccessFlags.Read);
                builder.UseBuffer(ctx.Counters, AccessFlags.Read);
                builder.UseBuffer(ctx.Args, AccessFlags.Read);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc((PassData d, RasterGraphContext c) =>
                {
                    var mpb = m_HardwareBlock;
                    d.Ctx.SetViewConstants(mpb);
                    SetSceneBuffers(mpb);
                    mpb.SetBuffer(VGShaderIds.HwClusters, d.Ctx.View.HwClusters);
                    mpb.SetBuffer(VGShaderIds.Counters, d.Ctx.View.Counters);
                    mpb.SetFloat(FrontSign, Front(d.Ctx));
                    mpb.SetTexture(BaseMapsId, BaseMapsOrWhite); // alpha test
                    c.cmd.DrawProceduralIndirect(Matrix4x4.identity, m_Hardware, 0, MeshTopology.Triangles,
                        d.Ctx.View.Args, VGConstants.ArgsHwDraw * 4, mpb);
                });
            }
            VGPassMarks.Mark?.Invoke(rg, "VG raster HW " + (phase == VGPhase.Main ? "main" : "post"));
        }

        void DispatchRaster(PassData d, ComputeCommandBuffer cmd)
        {
            var ctx = d.Ctx;
            ctx.SetViewConstants(cmd, m_Compute);
            cmd.SetComputeFloatParam(m_Compute, FrontSign, Front(ctx));
            foreach (var k in new[] { m_RasterKernel, m_StatsArgsKernel, m_StatsKernel })
                cmd.SetComputeBufferParam(m_Compute, k, VGShaderIds.Counters, ctx.Counters);

            int raster = m_RasterKernel;
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.Clusters, ctx.Clusters);
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.Vertices, ctx.Vertices);
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.Triangles, ctx.Triangles);
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.Instances, ctx.Instances);
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.Materials, ctx.Materials); // two-sided and alpha-clip flags
            cmd.SetComputeTextureParam(m_Compute, raster, BaseMapsId, d.BaseMaps); // alpha test
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.SwClusters, ctx.SwClusters);
            cmd.SetComputeBufferParam(m_Compute, raster, VGShaderIds.VisBuffer, ctx.VisBuffer);
            cmd.SetComputeBufferParam(m_Compute, raster, StatsId, d.State.Stats);
            cmd.DispatchCompute(m_Compute, raster, ctx.Args, VGConstants.ArgsSwDispatch * 4);

            cmd.SetComputeBufferParam(m_Compute, m_StatsArgsKernel, StatsArgsId, d.State.StatsArgs);
            cmd.DispatchCompute(m_Compute, m_StatsArgsKernel, 1, 1, 1);
            cmd.SetComputeBufferParam(m_Compute, m_StatsKernel, VGShaderIds.Clusters, ctx.Clusters);
            cmd.SetComputeBufferParam(m_Compute, m_StatsKernel, VGShaderIds.HwClusters, ctx.HwClusters);
            cmd.SetComputeBufferParam(m_Compute, m_StatsKernel, StatsId, d.State.Stats);
            cmd.DispatchCompute(m_Compute, m_StatsKernel, d.State.StatsArgs, 0);
        }

        static void UseSceneBuffers(IBaseRenderGraphBuilder builder, VGFrameContext ctx)
        {
            builder.UseBuffer(ctx.Clusters, AccessFlags.Read);
            builder.UseBuffer(ctx.Vertices, AccessFlags.Read);
            builder.UseBuffer(ctx.Triangles, AccessFlags.Read);
            builder.UseBuffer(ctx.Instances, AccessFlags.Read);
            builder.UseBuffer(ctx.Materials, AccessFlags.Read); // two-sided and alpha-clip flags (both rasterisers)
        }

        static void SetSceneBuffers(MaterialPropertyBlock mpb)
        {
            mpb.SetBuffer(VGShaderIds.Clusters, VGScene.ClusterBuffer);
            mpb.SetBuffer(VGShaderIds.Vertices, VGScene.VertexBuffer);
            mpb.SetBuffer(VGShaderIds.Triangles, VGScene.TriangleBuffer);
            mpb.SetBuffer(VGShaderIds.Instances, VGScene.InstanceBuffer);
            mpb.SetBuffer(VGShaderIds.Materials, VGScene.MaterialBuffer);
        }

        public void RecordResolve(RenderGraph rg, VGFrameContext ctx, ContextContainer frameData)
        {
            RecordResolveColor(rg, ctx, frameData);
        }

        const int GBufferPass = 4;
        static readonly int RenderingLayerId = Shader.PropertyToID("_VGRenderingLayer");
        readonly MaterialPropertyBlock m_GBufferBlock = new MaterialPropertyBlock();
        LocalKeyword m_KwNormalsOct, m_KwLayers, m_KwShadowMask;
        bool m_KeywordsReady;

        sealed class GBufferPassData
        {
            public VGFrameContext Ctx;
            public TextureHandle Color, Depth;
            public bool NormalsOct, Layers, ShadowMask;
        }

        /// <summary>
        /// Deferred renderers: writes the vis buffer into URP's GBuffer (after the GBuffer pass, before deferred lighting), so
        /// virtual geometry is lit by every light like the other opaques. Returns false, recording nothing, when this camera
        /// has no GBuffer (forward rendering, or deferred not supported this frame); the colour resolve is then used.
        /// </summary>
        public bool RecordResolveGBuffer(RenderGraph rg, VGFrameContext ctx, ContextContainer frameData)
        {
            var resources = frameData.Get<UniversalResourceData>();
            TextureHandle[] gb;
            try { gb = resources.gBuffer; } catch (InvalidOperationException) { return false; }
            // albedo, specular/metallic, normals, lighting (the camera colour), depth as colour, then the optional slices
            if (gb == null || gb.Length < 5) return false;
            for (int i = 0; i < gb.Length; i++) if (!gb[i].IsValid()) return false;
            var depth = resources.activeDepthTexture;
            if (!depth.IsValid()) return false;

            if (!m_KeywordsReady)
            {
                m_KwNormalsOct = new LocalKeyword(m_Resolve.shader, "_VG_GBUFFER_NORMALS_OCT");
                m_KwLayers = new LocalKeyword(m_Resolve.shader, "_VG_GBUFFER_LAYERS");
                m_KwShadowMask = new LocalKeyword(m_Resolve.shader, "_VG_GBUFFER_SHADOWMASK");
                m_KeywordsReady = true;
            }
            PackAmbient(RenderSettings.ambientProbe);

            using var builder = rg.AddRasterRenderPass<GBufferPassData>("VG Resolve (GBuffer)", out var data);
            data.Ctx = ctx;
            data.Color = resources.activeColorTexture;
            data.Depth = depth;
            // Accurate GBuffer normals are octahedral in an unsigned format; the default ones are a signed xyz.
            data.NormalsOct = rg.GetTextureDesc(gb[2]).format == UnityEngine.Experimental.Rendering.GraphicsFormat.R8G8B8A8_UNorm;
            for (int i = 5; i < gb.Length; i++)
            {
                // Rendering layers come first and are an unsigned integer format; the shadow mask is a colour.
                if (UnityEngine.Experimental.Rendering.GraphicsFormatUtility.IsUIntFormat(rg.GetTextureDesc(gb[i]).format)) data.Layers = true;
                else data.ShadowMask = true;
            }
            for (int i = 0; i < gb.Length; i++) builder.SetRenderAttachment(gb[i], i, AccessFlags.ReadWrite);
            builder.SetRenderAttachmentDepth(depth, AccessFlags.ReadWrite); // depth test, stencil write
            UseSceneBuffers(builder, ctx);
            builder.UseBuffer(ctx.SwClusters, AccessFlags.Read);
            builder.UseBuffer(ctx.HwClusters, AccessFlags.Read);
            builder.UseBuffer(ctx.VisBuffer, AccessFlags.Read);
            // URP publishes the normals GBuffer as a global. Reading all globals aliases this pass's
            // own render attachment. The deferred fragment reads only the main shadow map for GI.
            var mainShadow = resources.mainShadowsTexture;
            if (mainShadow.IsValid()) builder.UseTexture(mainShadow, AccessFlags.Read);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc((GBufferPassData d, RasterGraphContext c) =>
            {
                var mpb = m_GBufferBlock;
                d.Ctx.SetViewConstants(mpb);
                SetSceneBuffers(mpb);
                mpb.SetBuffer(VGShaderIds.SwClusters, d.Ctx.View.SwClusters);
                mpb.SetBuffer(VGShaderIds.HwClusters, d.Ctx.View.HwClusters);
                mpb.SetBuffer(VGShaderIds.VisBuffer, d.Ctx.View.VisBuffer);
                mpb.SetFloat(DebugView, (int)VGDebugOverride.Get(d.Ctx.CameraData.camera, d.Ctx.Settings.debugView));
                mpb.SetFloat(FlipY, d.Ctx.CameraData.IsRenderTargetProjectionMatrixFlipped(d.Color, d.Depth) ? 0f : 1f);
                mpb.SetVectorArray(AmbientSH, m_SH);
                mpb.SetTexture("unity_SpecCube0", ReflectionProbe.defaultTexture);
                mpb.SetVector("unity_SpecCube0_HDR", ReflectionProbe.defaultTextureHDRDecodeValues);
                mpb.SetTexture(BaseMapsId, BaseMapsOrWhite);
                mpb.SetTexture(NormalMapsId, NormalMapsOrFlat);
                mpb.SetTexture(MaskMapsId, MaskMapsOrNeutral);
                mpb.SetInteger(RenderingLayerId, 1); // the Default rendering layer, as renderers get it by default
                c.cmd.SetKeyword(m_Resolve, m_KwNormalsOct, d.NormalsOct);
                c.cmd.SetKeyword(m_Resolve, m_KwLayers, d.Layers);
                c.cmd.SetKeyword(m_Resolve, m_KwShadowMask, d.ShadowMask);
                c.cmd.DrawProcedural(Matrix4x4.identity, m_Resolve, GBufferPass, MeshTopology.Triangles, 3, 1, mpb);
            });
            return true;
        }

        void RecordResolveColor(RenderGraph rg, VGFrameContext ctx, ContextContainer frameData)
        {
            var resources = frameData.Get<UniversalResourceData>();
            PackAmbient(RenderSettings.ambientProbe);

            using var builder = rg.AddRasterRenderPass<PassData>("VG Resolve", out var data);
            data.Ctx = ctx;
            data.Color = resources.activeColorTexture;
            data.Depth = resources.activeDepthTexture;
            builder.SetRenderAttachment(data.Color, 0, AccessFlags.ReadWrite);
            builder.SetRenderAttachmentDepth(data.Depth, AccessFlags.ReadWrite);
            UseSceneBuffers(builder, ctx);
            builder.UseBuffer(ctx.SwClusters, AccessFlags.Read);
            builder.UseBuffer(ctx.HwClusters, AccessFlags.Read);
            builder.UseBuffer(ctx.VisBuffer, AccessFlags.Read);
            builder.UseAllGlobalTextures(true); // shadow maps
            builder.AllowPassCulling(false);
            builder.SetRenderFunc((PassData d, RasterGraphContext c) =>
            {
                var mpb = m_ResolveBlock;
                d.Ctx.SetViewConstants(mpb);
                SetSceneBuffers(mpb);
                mpb.SetBuffer(VGShaderIds.SwClusters, d.Ctx.View.SwClusters);
                mpb.SetBuffer(VGShaderIds.HwClusters, d.Ctx.View.HwClusters);
                mpb.SetBuffer(VGShaderIds.VisBuffer, d.Ctx.View.VisBuffer);
                mpb.SetFloat(DebugView, (int)VGDebugOverride.Get(d.Ctx.CameraData.camera, d.Ctx.Settings.debugView));
                mpb.SetFloat(FlipY, d.Ctx.CameraData.IsRenderTargetProjectionMatrixFlipped(d.Color, d.Depth) ? 0f : 1f);
                mpb.SetVectorArray(AmbientSH, m_SH);
                // Per-object data a full-screen draw does not get: the default environment reflection.
                mpb.SetTexture("unity_SpecCube0", ReflectionProbe.defaultTexture);
                mpb.SetVector("unity_SpecCube0_HDR", ReflectionProbe.defaultTextureHDRDecodeValues);
                mpb.SetTexture(BaseMapsId, BaseMapsOrWhite);
                mpb.SetTexture(NormalMapsId, NormalMapsOrFlat);
                mpb.SetTexture(MaskMapsId, MaskMapsOrNeutral);
                c.cmd.DrawProcedural(Matrix4x4.identity, m_Resolve, 0, MeshTopology.Triangles, 3, 1, mpb);
            });
        }

        /// <summary>Writes the vis buffer's depth into <paramref name="depth"/> (for URP's prepass depth texture).</summary>
        public void RecordDepthExport(RenderGraph rg, VGFrameContext ctx, TextureHandle depth, bool isDepthAttachment = false)
        {
            // URP gives the depth texture a colour format (a copy) when a depth-normals prepass or MSAA is in play; a
            // depth attachment would not fit then, so VG's depth is blended into the colour copy instead.
            bool colour = !isDepthAttachment && !UnityEngine.Experimental.Rendering.GraphicsFormatUtility.IsDepthFormat(rg.GetTextureDesc(depth).format);
            using var builder = rg.AddRasterRenderPass<PassData>(colour ? "VG Depth Export (color)" : "VG Depth Export", out var data);
            data.Ctx = ctx;
            data.Depth = depth;
            data.ColourDepth = colour;
            if (colour) builder.SetRenderAttachment(depth, 0, AccessFlags.ReadWrite);
            else builder.SetRenderAttachmentDepth(depth, AccessFlags.ReadWrite);
            builder.UseBuffer(ctx.VisBuffer, AccessFlags.Read);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc((PassData d, RasterGraphContext c) =>
            {
                var mpb = m_DepthBlock;
                d.Ctx.SetViewConstants(mpb);
                mpb.SetBuffer(VGShaderIds.VisBuffer, d.Ctx.View.VisBuffer);
                mpb.SetFloat(FlipY, d.Ctx.CameraData.IsRenderTargetProjectionMatrixFlipped(d.Depth, d.Depth) ? 0f : 1f);
                int pass = d.ColourDepth ? (SystemInfo.usesReversedZBuffer ? DepthColorMaxPass : DepthColorMinPass) : DepthPass;
                c.cmd.DrawProcedural(Matrix4x4.identity, m_Resolve, pass, MeshTopology.Triangles, 3, 1, mpb);
            });
        }

        void PackAmbient(SphericalHarmonicsL2 sh)
        {
            for (int c = 0; c < 3; c++)
            {
                m_SH[c] = new Vector4(sh[c, 3], sh[c, 1], sh[c, 2], sh[c, 0] - sh[c, 6]);
                m_SH[3 + c] = new Vector4(sh[c, 4], sh[c, 5], sh[c, 6] * 3f, sh[c, 7]);
            }
            m_SH[6] = new Vector4(sh[0, 8], sh[1, 8], sh[2, 8], 1f);
        }

        public void Dispose()
        {
            CoreUtils.Destroy(m_Hardware);
            CoreUtils.Destroy(m_Resolve);
            m_BaseMapsHandle?.Release();
            m_BaseMapsHandle = null;
            LastVisBuffer = null;
        }
    }
}
