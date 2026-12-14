// The frame order of the backend calls is part of the contract (DESIGN.md "Frame order"). Raster (cull, raster, HZB)
// and resolve (shading) are separate URP passes, so that work which needs VG depth, such as a screen-space shadow
// projection, can run between them.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;
using UnityEngine.Serialization;

namespace VirtualGeometry
{
    [UnityEngine.Icon("Packages/com.twest.virtualgeometry/Editor/Icons/AgesVirtualgeometryAsset.png")]
    public sealed class VirtualGeometryRendererFeature : ScriptableRendererFeature
    {
        public VGSettings settings = new VGSettings();
        [Tooltip("When culling, rasterisation and the HZB run. VG depth is available from here on.")]
        public RenderPassEvent rasterEvent = RenderPassEvent.AfterRenderingPrePasses;
        [Tooltip("When the vis buffer is shaded into URP's color and depth. Shadow textures must be ready by then.")]
        [FormerlySerializedAs("passEvent")] public RenderPassEvent resolveEvent = RenderPassEvent.BeforeRenderingOpaques;
        [Tooltip("Render virtual geometry into URP's main light shadow map (same LOD cut as the camera).")]
        public bool castShadows = true;

        [Tooltip("Texture arrays for converted objects (base, normal and mask slices). Use VG builds and assigns it.")]
        public VGTextureSet textureSet;

        VGPass m_Pass;
        VGResolvePass m_Resolve;
        VGGBufferPass m_GBuffer;
        Raster.VGShadowPass m_Shadows;

        public override void Create()
        {
            VGDummyBuffers.Bind();
            m_Pass?.Dispose();
            m_Pass = new VGPass(settings) { renderPassEvent = rasterEvent };
            m_Resolve = new VGResolvePass(m_Pass) { renderPassEvent = (RenderPassEvent)Mathf.Max((int)resolveEvent, (int)rasterEvent) };
            // Deferred renderers: into the GBuffer before deferred lighting. Forward renderers have no GBuffer and record
            // this pass before their opaques, where it does nothing and the colour resolve runs as before.
            m_GBuffer = new VGGBufferPass(m_Pass) { renderPassEvent = RenderPassEvent.AfterRenderingGbuffer };
            m_Shadows?.Dispose();
            m_Shadows = new Raster.VGShadowPass(settings) { renderPassEvent = RenderPassEvent.AfterRenderingShadows };
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            RenderPipelineManager.beginCameraRendering += OnBeginCamera;
        }

        // Before URP culls: makes sure the main light has a shadow caster, so URP renders a shadow map to add to.
        void OnBeginCamera(ScriptableRenderContext context, Camera camera)
        {
            if (castShadows && isActive && VGScene.Enabled && Renders(camera.cameraType)) m_Shadows?.SubmitCasterBounds(camera);
        }

        static bool Renders(CameraType type) => type != CameraType.Preview && type != CameraType.Reflection;

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (!Renders(renderingData.cameraData.cameraType) || !VGScene.Enabled) return;
            VGDummyBuffers.Bind();
            if (textureSet != null) textureSet.Bind();
            if (castShadows) renderer.EnqueuePass(m_Shadows);
            renderer.EnqueuePass(m_Pass);
            renderer.EnqueuePass(m_GBuffer);
            renderer.EnqueuePass(m_Resolve);
        }

        protected override void Dispose(bool disposing)
        {
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            m_Pass?.Dispose();
            m_Pass = null;
            m_Resolve = null;
            m_GBuffer = null;
            m_Shadows?.Dispose();
            m_Shadows = null;
        }

        /// <summary>Releases the GPU resources of views whose camera was destroyed (checked when a new camera appears).</summary>
        internal static void PurgeDestroyedCameras<T>(Dictionary<Camera, T> views) where T : class
        {
            List<Camera> dead = null;
            foreach (var cam in views.Keys) if (cam == null) (dead ??= new List<Camera>()).Add(cam);
            if (dead == null) return;
            foreach (var cam in dead)
            {
                var value = views[cam];
                if (value is System.IDisposable d) d.Dispose();
                else if (value is System.IDisposable[] many) foreach (var m in many) m?.Dispose();
                views.Remove(cam);
            }
        }

        sealed class VGResolvePass : ScriptableRenderPass
        {
            readonly VGPass m_Raster;

            public VGResolvePass(VGPass raster) { m_Raster = raster; }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
            {
                if (!frameData.Contains<VGFrameData>()) return; // the raster pass recorded nothing for this camera
                if (frameData.Get<VGFrameData>().ResolvedToGBuffer) return; // deferred: already lit as part of the GBuffer
                var mark = VGPassMarks.Mark;
                mark?.Invoke(rg, "URP between VG raster and resolve");
                m_Raster.Raster.RecordResolve(rg, frameData.Get<VGFrameData>().Context, frameData);
                mark?.Invoke(rg, "VG resolve");
            }
        }

        sealed class VGGBufferPass : ScriptableRenderPass
        {
            readonly VGPass m_Raster;

            public VGGBufferPass(VGPass raster) { m_Raster = raster; }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
            {
                if (!frameData.Contains<VGFrameData>()) return;
                var frame = frameData.Get<VGFrameData>();
                if (frame.Context == null || !(m_Raster.Raster is Raster.VGGpuRaster gpu)) return;
                var mark = VGPassMarks.Mark;
                if (gpu.RecordResolveGBuffer(rg, frame.Context, frameData))
                {
                    frame.ResolvedToGBuffer = true;
                    mark?.Invoke(rg, "VG resolve (GBuffer)");
                }
            }
        }

        sealed class VGPass : ScriptableRenderPass
        {
            readonly VGSettings m_Settings;
            readonly Dictionary<Camera, VGViewResources> m_Views = new Dictionary<Camera, VGViewResources>();
            readonly VGFrameContext m_Ctx = new VGFrameContext();
            IVGCullingBackend m_Culling;
            IVGRasterBackend m_Raster;
            bool m_ForceStub;

            public IVGRasterBackend Raster => m_Raster;

            public VGPass(VGSettings s) { m_Settings = s; }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
            {
                VGScene.EnsureGpuData();
                if (VGScene.InstanceCount == 0 || VGScene.ClusterBuffer == null) return;

                if (m_Culling == null || m_ForceStub != m_Settings.forceStubCulling)
                {
                    m_Culling?.Dispose();
                    m_ForceStub = m_Settings.forceStubCulling;
                    m_Culling = VGBackends.CreateCulling(m_ForceStub);
                }
                m_Raster ??= VGBackends.CreateRaster();
                if (!m_Raster.IsSupported)
                {
                    VGScene.Enabled = false; // components switch to their fallback renderers
                    Debug.LogWarning("VirtualGeometry: GPU lacks 64-bit buffer atomics; falling back to ordinary meshes.");
                    return;
                }

                var cameraData = frameData.Get<UniversalCameraData>();
                var cam = cameraData.camera;
                if (!m_Views.TryGetValue(cam, out var view))
                {
                    PurgeDestroyedCameras(m_Views);
                    m_Views[cam] = view = new VGViewResources();
                }
                var desc = cameraData.cameraTargetDescriptor;
                view.Ensure(desc.width, desc.height, m_Settings.maxVisibleClusters);

                m_Ctx.Setup(rg, cameraData, view, m_Settings);

                // ---- Frame order (contract) ----
                var mark = VGPassMarks.Mark;
                mark?.Invoke(rg, "URP before VG raster");
                m_Raster.RecordClear(rg, m_Ctx);
                mark?.Invoke(rg, "VG clear");
                m_Culling.RecordCull(rg, m_Ctx, VGPhase.Main);       // vs last frame's HZB
                mark?.Invoke(rg, "VG cull main");
                m_Raster.RecordRaster(rg, m_Ctx, VGPhase.Main);
                m_Culling.RecordBuildHzb(rg, m_Ctx, VGPhase.Main);   // HZB from what is drawn so far
                mark?.Invoke(rg, "VG HZB main");
                if (m_Culling.HasPostPhase)
                {
                    m_Culling.RecordCull(rg, m_Ctx, VGPhase.Post);   // re-test Main's occluded set vs the new HZB
                    mark?.Invoke(rg, "VG cull post");
                    m_Raster.RecordRaster(rg, m_Ctx, VGPhase.Post);
                    m_Culling.RecordBuildHzb(rg, m_Ctx, VGPhase.Post); // final HZB, kept for next frame
                    mark?.Invoke(rg, "VG HZB post");
                }

                // With a depth prepass, _CameraDepthTexture is already filled and never copied again: add VG to it. URP makes
                // it a colour-format copy when a depth-normals prepass (the shadows feature asks for one) or MSAA is in play;
                // VG depth is blended into that too, or the sky and screen-space passes would see VG pixels as empty sky.
                // (Without a prepass it is a copy of the depth buffer made after opaques, which includes VG.)
                var depthTexture = frameData.Get<UniversalResourceData>().cameraDepthTexture;
                var resources = frameData.Get<UniversalResourceData>();
                if (m_Raster is Raster.VGGpuRaster gpu)
                {
                    if (depthTexture.IsValid())
                    {
                        gpu.RecordDepthExport(rg, m_Ctx, depthTexture);
                        mark?.Invoke(rg, "VG depth export");
                    }
                    // The depth buffer URP draws opaques into: with VG depth in it before the GBuffer and forward opaques, ordinary
                    // meshes behind a VG surface fail the depth test instead of being drawn (and lit, and seen by passes that read
                    // the GBuffer) and overwritten later.
                    var active = resources.activeDepthTexture;
                    // (When it is the imported back buffer it has no descriptor to ask; it is a depth attachment by definition.)
                    if (active.IsValid() && !active.Equals(depthTexture))
                    {
                        gpu.RecordDepthExport(rg, m_Ctx, active, isDepthAttachment: true);
                        mark?.Invoke(rg, "VG depth export (active depth)");
                    }
                }
                frameData.GetOrCreate<VGFrameData>().Context = m_Ctx;

                view.PrevViewProj = m_Ctx.ViewProj;
                view.FrameIndex++;
            }

            public void Dispose()
            {
                foreach (var v in m_Views.Values) v.Dispose();
                m_Views.Clear();
                m_Culling?.Dispose(); m_Culling = null;
                m_Raster?.Dispose(); m_Raster = null;
            }
        }
    }
}
