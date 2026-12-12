// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Keeps each camera's global distance field up to date and
// publishes it to every shader (see ShaderLibrary/ages_sdf_sample.hlsl).
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.RenderGraphModule.Util;
using UnityEngine.Rendering.Universal;

namespace Ages.Sdf.Rendering
{
    [DisallowMultipleRendererFeature("AGES Distance Fields")]
    [UnityEngine.Icon("Packages/com.twest.ages.sdf/Editor/Icons/AgesSdfAsset.png")]
    public sealed class AgesSdfRendererFeature : ScriptableRendererFeature
    {
        [SerializeField] ComputeShader upload;
        [SerializeField] ComputeShader globalField;
        [Tooltip("Half extent of the outermost clipmap in meters. 0 uses the library default (200).")]
        [Min(0)] public float viewDistance;
        [Tooltip("Voxels per clipmap edge. 0 uses the library default (128).")]
        [Min(0)] public int clipmapResolution;
        [SerializeField] ComputeShader debug;
        [Tooltip("Draw a ray march of the global distance field over the camera.")]
        public bool debugView;

        SdfPass _pass;
        DebugPass _debug;

        public override void Create()
        {
#if UNITY_EDITOR
            const string root = "Packages/com.twest.ages.sdf/Shaders/Unity/";
            if (upload == null) upload = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(root + "AgesSdfUpload.compute");
            if (globalField == null) globalField = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(root + "AgesSdfGlobal.compute");
            if (debug == null) debug = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(root + "AgesSdfDebug.compute");
#endif
            _pass?.Dispose();
            _pass = upload != null && globalField != null
                ? new SdfPass(this) { renderPassEvent = RenderPassEvent.BeforeRendering }
                : null;
            _debug = _pass != null && debug != null
                ? new DebugPass(this, _pass) { renderPassEvent = RenderPassEvent.AfterRenderingPostProcessing }
                : null;
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var type = renderingData.cameraData.camera.cameraType;
            if (_pass == null || SdfWorld.Active == null || !SdfWorld.Active.IsReady ||
                type == CameraType.Preview || type == CameraType.Reflection || !AgesGraphics.CanRun("Distance Fields"))
                return;
            renderer.EnqueuePass(_pass);
            if (debugView && _debug != null) renderer.EnqueuePass(_debug);
        }

        protected override void Dispose(bool disposing)
        {
            _pass?.Dispose();
            _pass = null;
        }

        sealed class DebugPass : ScriptableRenderPass
        {
            class PassData
            {
                public ComputeShader shader;
                public int kernel, width, height;
                public float distance;
                public Matrix4x4 pixelToWorld;
                public TextureHandle output;
            }

            readonly AgesSdfRendererFeature _feature;
            readonly SdfPass _source;

            public DebugPass(AgesSdfRendererFeature feature, SdfPass source)
            {
                _feature = feature;
                _source = source;
            }

            public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
            {
                var camera = frameData.Get<UniversalCameraData>();
                if (_source.Published != camera.camera) return;
                var resources = frameData.Get<UniversalResourceData>();
                int width = camera.cameraTargetDescriptor.width, height = camera.cameraTargetDescriptor.height;
                var output = renderGraph.CreateTexture(new TextureDesc(width, height)
                {
                    format = GraphicsFormat.R8G8B8A8_UNorm,
                    enableRandomWrite = true,
                    name = "_AgesSdfDebugView",
                    filterMode = FilterMode.Point,
                });
                var pixelToClip = Matrix4x4.identity;
                pixelToClip.m00 = 2f / width;
                pixelToClip.m03 = -1f;
                pixelToClip.m11 = -2f / height;
                pixelToClip.m13 = 1f;

                using (var builder = renderGraph.AddComputePass<PassData>("AGES Distance Fields Debug", out var data))
                {
                    data.shader = _feature.debug;
                    data.kernel = _feature.debug.FindKernel("AgesSdfDebugGlobal");
                    data.width = width;
                    data.height = height;
                    data.distance = _feature.viewDistance > 0f ? _feature.viewDistance : 200f;
                    data.pixelToWorld = (GL.GetGPUProjectionMatrix(camera.GetProjectionMatrix(), true) * camera.GetViewMatrix()).inverse
                                        * pixelToClip;
                    data.output = output;
                    builder.UseTexture(output, AccessFlags.Write);
                    builder.AllowPassCulling(false);
                    builder.SetRenderFunc(static (PassData d, ComputeGraphContext context) =>
                    {
                        context.cmd.SetComputeTextureParam(d.shader, d.kernel, "_AgesSdfDebugOutput", d.output);
                        context.cmd.SetComputeMatrixParam(d.shader, "_AgesSdfPixelToWorld", d.pixelToWorld);
                        context.cmd.SetComputeFloatParam(d.shader, "_AgesSdfDebugDistance", d.distance);
                        context.cmd.DispatchCompute(d.shader, d.kernel, (d.width + 7) / 8, (d.height + 7) / 8, 1);
                    });
                }
                renderGraph.AddBlitPass(output, resources.activeColorTexture, Vector2.one, Vector2.zero,
                                        passName: "AGES Distance Fields Debug Blit");
            }
        }

        sealed unsafe class SdfPass : ScriptableRenderPass, IDisposable
        {
            const int MaxGroups = 65535;
            const int MipPasses = 5; // odd: the last pass lands in Coarse

            class PassData
            {
                public SdfPass pass;
                public SdfViewGpu gpu;
                public AgesSdfFrameCounts counts;
            }

            readonly AgesSdfRendererFeature _feature;
            readonly Dictionary<Camera, SdfViewGpu> _views = new Dictionary<Camera, SdfViewGpu>();
            AgesSdfScene _scene;
            uint _generation;
            bool _reported;

            /// <summary>The camera whose field the shader globals hold in the graph being recorded.</summary>
            public Camera Published { get; private set; }

            public SdfPass(AgesSdfRendererFeature feature) => _feature = feature;

            public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
            {
                var camera = frameData.Get<UniversalCameraData>().camera;
                Published = null;
                if (!Plan(camera, out var gpu, out var counts)) return;
                Published = camera;

                using var builder = renderGraph.AddUnsafePass<PassData>("AGES Distance Fields", out var data);
                data.pass = this;
                data.gpu = gpu;
                data.counts = counts;
                builder.AllowPassCulling(false); // the library already counts this frame as uploaded
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                    d.pass.Execute(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
            }

            // Plans and writes one frame on the main thread and fills the GPU buffers.
            bool Plan(Camera camera, out SdfViewGpu gpu, out AgesSdfFrameCounts counts)
            {
                gpu = null;
                counts = default;
                var world = SdfWorld.Active;
                if (world == null || !world.IsReady) return false;
                var handle = SdfSystem.Handle;
                handle.Complete(); // MAIN calls

                if (world.Scene.id != _scene.id)
                {
                    Dispose(); // the old scene took its views with it
                    _scene = world.Scene;
                    _generation = handle.Generation;
                }
                if (handle.Generation != _generation)
                {
                    foreach (var v in _views.Values) handle.Api.view_invalidate(handle.Context, _scene, v.View);
                    _generation = handle.Generation;
                }

                if (!_views.TryGetValue(camera, out gpu) && !TryCreate(camera, out gpu)) return false;

                var sizes = new AgesSdfViewResources
                {
                    size = (uint)sizeof(AgesSdfViewResources),
                    version = AgesSdfH.AGES_SDF_VIEW_RESOURCES_VERSION,
                };
                if (!Ok(handle.Api.view_resources(handle.Context, _scene, gpu.View, &sizes), "view_resources"))
                {
                    // The view is gone (the library was reopened): make a new one next frame.
                    gpu.Dispose();
                    _views.Remove(camera);
                    return false;
                }
                // New GPU resources are empty: have everything uploaded again.
                if (gpu.Ensure(sizes)) handle.Api.view_invalidate(handle.Context, _scene, gpu.View);

                var input = new AgesSdfFrameInput
                {
                    size = (uint)sizeof(AgesSdfFrameInput),
                    version = AgesSdfH.AGES_SDF_FRAME_INPUT_VERSION,
                };
                var position = camera.transform.position;
                for (int a = 0; a < 3; ++a) input.camera_position[a] = position[a];

                AgesSdfFrameCounts n = new AgesSdfFrameCounts
                {
                    size = (uint)sizeof(AgesSdfFrameCounts),
                    version = AgesSdfH.AGES_SDF_FRAME_COUNTS_VERSION,
                };
                if (!Ok(handle.Api.view_prepare(handle.Context, _scene, gpu.View, &input, &n), "view_prepare")) return false;

                gpu.Objects.Reserve(n.objects);
                gpu.AssetMips.Reserve(n.asset_mips);
                gpu.IndirectionWrites.Reserve(n.indirection_writes);
                gpu.BrickUploads.Reserve(n.brick_uploads);
                gpu.BrickData.Reserve(n.brick_uploads * (AgesSdfH.AGES_SDF_BRICK_BYTES / 4u));
                gpu.PageTableWrites.Reserve(n.page_table_writes);
                gpu.PageJobs.Reserve(n.page_jobs);
                gpu.PageObjects.Reserve(n.page_objects);

                var bytes = gpu.BrickData.View;
                bytes.count *= 4;
                bytes.stride = 1;
                var buffers = new AgesSdfFrameBuffers
                {
                    size = (uint)sizeof(AgesSdfFrameBuffers),
                    version = AgesSdfH.AGES_SDF_FRAME_BUFFERS_VERSION,
                    objects = gpu.Objects.View,
                    asset_mips = gpu.AssetMips.View,
                    indirection_writes = gpu.IndirectionWrites.View,
                    brick_uploads = gpu.BrickUploads.View,
                    brick_data = bytes,
                    page_table_writes = gpu.PageTableWrites.View,
                    page_jobs = gpu.PageJobs.View,
                    page_objects = gpu.PageObjects.View,
                };
                AgesSdfGpuConstants constants;
                if (!Ok(handle.Api.view_write(handle.Context, _scene, gpu.View, &buffers, &constants), "view_write")) return false;

                gpu.Objects.Upload(n.objects);
                gpu.AssetMips.Upload(n.asset_mips);
                gpu.IndirectionWrites.Upload(n.indirection_writes);
                gpu.BrickUploads.Upload(n.brick_uploads);
                gpu.BrickData.Upload(n.brick_uploads * (AgesSdfH.AGES_SDF_BRICK_BYTES / 4u));
                gpu.PageTableWrites.Upload(n.page_table_writes);
                gpu.PageJobs.Upload(n.page_jobs);
                gpu.PageObjects.Upload(n.page_objects);
                var one = new NativeArray<AgesSdfGpuConstants>(1, Allocator.Temp);
                one[0] = constants;
                gpu.Constants.SetData(one);
                one.Dispose();
                counts = n;
                return true;
            }

            bool TryCreate(Camera camera, out SdfViewGpu gpu)
            {
                gpu = null;
                Prune();
                var handle = SdfSystem.Handle;
                var desc = new AgesSdfViewDesc
                {
                    size = (uint)sizeof(AgesSdfViewDesc),
                    version = AgesSdfH.AGES_SDF_VIEW_DESC_VERSION,
                };
                if (!Ok(handle.Api.default_view_desc(handle.Context, &desc), "default_view_desc")) return false;
                if (_feature.viewDistance > 0f) desc.view_distance = _feature.viewDistance;
                if (_feature.clipmapResolution > 0) desc.clipmap_resolution = (uint)_feature.clipmapResolution;
                AgesSdfView view;
                if (!Ok(handle.Api.view_create(handle.Context, _scene, &desc, &view), "view_create")) return false;
                gpu = new SdfViewGpu { View = view };
                _views.Add(camera, gpu);
                return true;
            }

            bool Ok(int result, string call)
            {
                if (result == AgesAbiH.AGES_OK) return true;
                if (!_reported) Debug.LogError($"[ages:sdf] {call} failed: {AgesCore.ResultName(result)}");
                _reported = true;
                return false;
            }

            void Execute(PassData d, CommandBuffer cmd)
            {
                var g = d.gpu;
                var n = d.counts;
                var upload = _feature.upload;
                var field = _feature.globalField;
                int constantSize = sizeof(AgesSdfGpuConstants);

                int k = upload.FindKernel("AgesSdfUploadBricks");
                cmd.SetComputeBufferParam(upload, k, "_AgesSdfBrickUploads", g.BrickUploads.Buffer);
                cmd.SetComputeBufferParam(upload, k, "_AgesSdfBrickData", g.BrickData.Buffer);
                cmd.SetComputeTextureParam(upload, k, "_AgesSdfBrickAtlasRW", g.BrickAtlas);
                for (int first = 0; first < n.brick_uploads; first += MaxGroups)
                {
                    cmd.SetComputeIntParam(upload, "_AgesSdfFirstUpload", first);
                    cmd.DispatchCompute(upload, k, Math.Min((int)n.brick_uploads - first, MaxGroups), 1, 1);
                }

                if (n.indirection_writes > 0)
                {
                    k = upload.FindKernel("AgesSdfWriteIndirection");
                    cmd.SetComputeBufferParam(upload, k, "_AgesSdfWrites", g.IndirectionWrites.Buffer);
                    cmd.SetComputeBufferParam(upload, k, "_AgesSdfIndirectionRW", g.Indirection);
                    cmd.SetComputeIntParam(upload, "_AgesSdfWriteCount", (int)n.indirection_writes);
                    cmd.DispatchCompute(upload, k, ((int)n.indirection_writes + 63) / 64, 1, 1);
                }
                if (n.page_table_writes > 0)
                {
                    k = upload.FindKernel("AgesSdfWritePageTable");
                    cmd.SetComputeBufferParam(upload, k, "_AgesSdfWrites", g.PageTableWrites.Buffer);
                    cmd.SetComputeTextureParam(upload, k, "_AgesSdfPageTableRW", g.PageTable);
                    cmd.SetComputeIntParam(upload, "_AgesSdfPagesPerEdge", g.PageTable.width);
                    cmd.SetComputeIntParam(upload, "_AgesSdfWriteCount", (int)n.page_table_writes);
                    cmd.DispatchCompute(upload, k, ((int)n.page_table_writes + 63) / 64, 1, 1);
                }

                cmd.SetComputeConstantBufferParam(field, "AgesSdfConstants", g.Constants, 0, constantSize);
                if (n.page_jobs > 0)
                {
                    k = field.FindKernel("AgesSdfCompositePages");
                    BindObjects(cmd, field, k, g);
                    cmd.SetComputeBufferParam(field, k, "_AgesSdfPageJobs", g.PageJobs.Buffer);
                    cmd.SetComputeBufferParam(field, k, "_AgesSdfPageObjects", g.PageObjects.Buffer);
                    cmd.SetComputeTextureParam(field, k, "_AgesSdfPageAtlas", g.PageAtlas);
                    // Full-layer pages read static ones, so the static jobs (first in the list) finish first.
                    int statics = 0;
                    while (statics < n.page_jobs && g.PageJobs.Data[statics].layer == 0) ++statics;
                    Composite(cmd, field, k, 0, statics);
                    Composite(cmd, field, k, statics, (int)n.page_jobs);
                }

                uint resolution = g.Sizes.mip_texels[0];
                int groups = ((int)resolution + 3) / 4;
                for (int clipmap = 0; clipmap < AgesSdfH.AGES_SDF_MAX_CLIPMAPS; ++clipmap)
                {
                    if ((n.clipmap_mask & (1u << clipmap)) == 0) continue;
                    cmd.SetComputeIntParam(field, "_AgesSdfMipClipmap", clipmap);
                    cmd.SetComputeIntParam(field, "_AgesSdfMipResolution", (int)resolution);
                    k = field.FindKernel("AgesSdfCoarseFromPages");
                    cmd.SetComputeTextureParam(field, k, "_AgesSdfPageTable", g.PageTable);
                    cmd.SetComputeTextureParam(field, k, "_AgesSdfPagesRead", g.PageAtlas);
                    cmd.SetComputeTextureParam(field, k, "_AgesSdfCoarseOut", g.CoarseScratch);
                    cmd.DispatchCompute(field, k, groups, groups, groups);

                    k = field.FindKernel("AgesSdfCoarsePropagate");
                    for (int i = 0; i < MipPasses; ++i)
                    {
                        bool fromScratch = (i & 1) == 0;
                        cmd.SetComputeTextureParam(field, k, "_AgesSdfCoarsePrevious", fromScratch ? g.CoarseScratch : g.Coarse);
                        cmd.SetComputeTextureParam(field, k, "_AgesSdfCoarseOut", fromScratch ? g.Coarse : g.CoarseScratch);
                        cmd.DispatchCompute(field, k, groups, groups, groups);
                    }
                }

                cmd.SetGlobalConstantBuffer(g.Constants, "AgesSdfConstants", 0, constantSize);
                cmd.SetGlobalBuffer("_AgesSdfObjects", g.Objects.Buffer);
                cmd.SetGlobalBuffer("_AgesSdfAssetMips", g.AssetMips.Buffer);
                cmd.SetGlobalBuffer("_AgesSdfIndirection", g.Indirection);
                cmd.SetGlobalTexture("_AgesSdfBrickAtlas", g.BrickAtlas);
                cmd.SetGlobalTexture("_AgesSdfPageAtlas", g.PageAtlas);
                cmd.SetGlobalTexture("_AgesSdfPageTable", g.PageTable);
                cmd.SetGlobalTexture("_AgesSdfCoarse", g.Coarse);
            }

            static void BindObjects(CommandBuffer cmd, ComputeShader cs, int kernel, SdfViewGpu g)
            {
                cmd.SetComputeBufferParam(cs, kernel, "_AgesSdfObjects", g.Objects.Buffer);
                cmd.SetComputeBufferParam(cs, kernel, "_AgesSdfAssetMips", g.AssetMips.Buffer);
                cmd.SetComputeBufferParam(cs, kernel, "_AgesSdfIndirection", g.Indirection);
                cmd.SetComputeTextureParam(cs, kernel, "_AgesSdfBrickAtlas", g.BrickAtlas);
            }

            static void Composite(CommandBuffer cmd, ComputeShader cs, int kernel, int from, int to)
            {
                for (int first = from; first < to; first += MaxGroups)
                {
                    cmd.SetComputeIntParam(cs, "_AgesSdfFirstJob", first);
                    cmd.DispatchCompute(cs, kernel, Math.Min(to - first, MaxGroups), 1, 1);
                }
            }

            // Views of destroyed cameras, so their slots can be used again.
            void Prune()
            {
                List<Camera> dead = null;
                foreach (var camera in _views.Keys)
                    if (camera == null) (dead ??= new List<Camera>()).Add(camera);
                if (dead == null) return;
                foreach (var camera in dead)
                {
                    Destroy(_views[camera]);
                    _views.Remove(camera);
                }
            }

            void Destroy(SdfViewGpu gpu)
            {
                var handle = SdfSystem.Handle;
                var world = SdfWorld.Active;
                if (handle.IsAttached && world != null && world.Scene.id == _scene.id)
                {
                    handle.Complete();
                    handle.Api.view_destroy(handle.Context, _scene, gpu.View);
                }
                gpu.Dispose();
            }

            public void Dispose()
            {
                foreach (var gpu in _views.Values) Destroy(gpu);
                _views.Clear();
                _reported = false;
            }
        }
    }
}
