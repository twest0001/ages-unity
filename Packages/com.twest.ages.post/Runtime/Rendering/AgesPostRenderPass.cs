// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Post.Rendering
{
    /// <summary>
    /// Builds the library's frame for a camera and records the passes that have
    /// shaders: depth of field, exposure (histogram or manual), local exposure,
    /// convolution bloom and lens flares, in that order.
    /// </summary>
    internal sealed unsafe class AgesPostRenderPass : ScriptableRenderPass, IDisposable
    {
        public AgesPostQualityAsset quality;

        static readonly int s_Constants = Shader.PropertyToID("AgesPostConstants");
        static readonly int s_Source = Shader.PropertyToID("_AgesPostSource");
        static readonly int s_Output = Shader.PropertyToID("_AgesPostOutput");
        static readonly int s_Histogram = Shader.PropertyToID("_AgesPostHistogram");
        static readonly int s_Exposure = Shader.PropertyToID("_AgesPostExposure");
        static readonly int s_Grid = Shader.PropertyToID("_AgesPostGrid");
        static readonly int s_Blurred = Shader.PropertyToID("_AgesPostBlurred");

        readonly PostShaderSet _shaders;
        readonly AgesPostLensFlarePasses _flares;
        readonly Dictionary<Camera, PostView> _views = new Dictionary<Camera, PostView>();
        readonly List<Camera> _dead = new List<Camera>();
        readonly AgesPostGpuConstants[] _constants = new AgesPostGpuConstants[1];
        readonly Material _scatterMaterial;
        string _lastError;

        class PassData
        {
            public AgesPostRenderPass pass;
            public PostView view;
            public TextureHandle source, target;
            public int width, height;
            public bool expose, histogram, local;
            public int gridCount, blurredWidth, blurredHeight;
            public TextureHandle depth, gather, gather2, background, foreground, background2, foreground2, scatterFg, scatterBg, hole, occlusion;
            public int maxSprites;
            public Vector4 lens, lens2;
            public int gatherWidth, gatherHeight, tileWidth, tileHeight;
            public int fftWidth, fftHeight;
            public bool rebuildKernel;
            public Texture kernelTexture, dirtTexture;
        }

        public AgesPostRenderPass(PostShaderSet shaders)
        {
            _shaders = shaders;
            if (shaders.lensFlares != null) _flares = new AgesPostLensFlarePasses(shaders.lensFlares);
            if (shaders.dofScatter != null) _scatterMaterial = CoreUtils.CreateEngineMaterial(shaders.dofScatter);
            renderPassEvent = RenderPassEvent.BeforeRenderingPostProcessing;
            requiresIntermediateTexture = true;
            PostSystem.Closed += Forget;
        }

        public void Dispose()
        {
            PostSystem.Closed -= Forget;
            if (_views.Count > 0 && PostSystem.Handle.IsAttached && PostSystem.TryGet(out var api, out var ctx))
                foreach (var view in _views.Values) api.view_destroy(ctx, view.handle);
            Forget();
            _flares?.Dispose();
            CoreUtils.Destroy(_scatterMaterial);
        }

        // The library closed: its handles are gone with it.
        void Forget()
        {
            foreach (var view in _views.Values) view.Dispose();
            _views.Clear();
        }

        void DropDeadCameras(in AgesPostApi api, void* ctx)
        {
            _dead.Clear();
            foreach (var pair in _views)
                if (pair.Key == null) _dead.Add(pair.Key);
            foreach (var camera in _dead)
            {
                api.view_destroy(ctx, _views[camera].handle);
                _views[camera].Dispose();
                _views.Remove(camera);
            }
        }

        PostView ViewFor(Camera camera, in AgesPostApi api, void* ctx)
        {
            if (_views.TryGetValue(camera, out var view)) return view;
            DropDeadCameras(api, ctx);
            var desc = new AgesPostViewDesc { size = (uint)sizeof(AgesPostViewDesc), version = AgesPostH.AGES_POST_VIEW_DESC_VERSION };
            AgesPostView handle;
            int r = api.view_create(ctx, &desc, &handle);
            if (r < 0)
            {
                Report("view_create", r);
                return null;
            }
            view = new PostView { handle = handle, lastTime = Time.realtimeSinceStartupAsDouble };
            _views.Add(camera, view);
            return view;
        }

        void Report(string what, int result)
        {
            string error = $"[ages:post] {what}: {AgesCore.ResultName(result)}";
            if (error == _lastError) return;
            _lastError = error;
            Debug.LogError(error);
        }

        static AgesPostFrameInput Input(Camera camera, UniversalCameraData cameraData, PostView view)
        {
            var target = cameraData.cameraTargetDescriptor;
            var projection = cameraData.GetProjectionMatrix();
            double now = Time.realtimeSinceStartupAsDouble;
            float delta = AgesPostRendererFeature.DeltaTimeOverride > 0f ? AgesPostRendererFeature.DeltaTimeOverride
                : Application.isPlaying ? Time.deltaTime : Mathf.Min((float)(now - view.lastTime), 0.25f);
            view.lastTime = now;

            var input = new AgesPostFrameInput
            {
                size = (uint)sizeof(AgesPostFrameInput),
                version = AgesPostH.AGES_POST_FRAME_INPUT_VERSION,
                view_width = (uint)target.width,
                view_height = (uint)target.height,
                buffer_width = (uint)target.width,
                buffer_height = (uint)target.height,
                horizontal_fov = camera.orthographic ? 0f : 2f * Mathf.Atan(1f / Mathf.Abs(projection.m00)),
                delta_time = delta,
                frame_index = (uint)Time.frameCount,
                // A cut drops the histories and jumps the exposure to its target: new cameras, scene loads, camera enables.
                flags = (camera.orthographic ? AgesPostH.AGES_POST_FRAME_ORTHOGRAPHIC : 0u) |
                        (view.snapFrames > 0 ? AgesPostH.AGES_POST_FRAME_CAMERA_CUT : 0u),
                last_exposure = view.lastExposure,
            };
            // Device depth to view depth, as Unity's _ZBufferParams does it.
            float n = camera.nearClipPlane, f = camera.farClipPlane;
            bool reversed = SystemInfo.usesReversedZBuffer;
            input.depth_params[0] = (reversed ? f / n - 1f : 1f - f / n) / f;
            input.depth_params[1] = (reversed ? 1f : f / n) / f;
            input.depth_params[2] = reversed ? n - f : f - n;
            input.depth_params[3] = reversed ? f : n;
            return input;
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var cameraData = frameData.Get<UniversalCameraData>();
            var resources = frameData.Get<UniversalResourceData>();
            if (resources.isActiveTargetBackBuffer) return;
            if (!PostSystem.TryGet(out var api, out var ctx)) return;
            var settings = PostSettingsBuilder.Build(VolumeManager.instance.stack, PostSystem.Defaults);
            if (settings.features == 0u) return;

            var camera = cameraData.camera;
            var view = ViewFor(camera, api, ctx);
            if (view == null) return;

            var qualityBlock = new AgesPostQuality { size = (uint)sizeof(AgesPostQuality), version = AgesPostH.AGES_POST_QUALITY_VERSION };
            int preset = quality != null ? (int)quality.preset : AgesPostH.AGES_POST_PRESET_DESKTOP;
            int r = api.quality_preset(ctx, preset, &qualityBlock);
            if (r >= 0)
            {
                // The transform buffers hold three complex channels: keep them under about 100 MB.
                uint wide = (uint)Mathf.Max(cameraData.cameraTargetDescriptor.width, cameraData.cameraTargetDescriptor.height);
                uint divisor = wide > 2048u ? 4u : wide > 1024u ? 2u : 1u;
                if (qualityBlock.bloom_resolution_divisor < divisor) qualityBlock.bloom_resolution_divisor = divisor;
                r = api.set_quality(ctx, &qualityBlock);
            }
            if (r < 0)
            {
                Report("set_quality", r);
                return;
            }

            view.BeginFrame(camera, Time.realtimeSinceStartupAsDouble);
            var input = Input(camera, cameraData, view);
            var output = new AgesPostFrameOutput { size = (uint)sizeof(AgesPostFrameOutput), version = AgesPostH.AGES_POST_FRAME_OUTPUT_VERSION };
            AgesPostGpuConstants constants;
            r = api.build_frame(ctx, view.handle, &input, &settings, &output, &constants);
            if (r < 0)
            {
                Report("build_frame", r);
                return;
            }
            view.output = output;
            if (view.snapFrames > 0) view.snapFrames--;
            bool local = (output.passes & AgesPostH.AGES_POST_PASS_LOCAL_EXPOSURE) != 0u;
            // Local exposure alone also sets APPLY_EXPOSURE.
            bool expose = (output.passes & AgesPostH.AGES_POST_PASS_APPLY_EXPOSURE) != 0u &&
                          (settings.features & AgesPostH.AGES_POST_FEATURE_EXPOSURE) != 0u;
            bool flares = _flares != null && (output.passes & AgesPostH.AGES_POST_PASS_LENS_FLARES) != 0u &&
                          output.sizes.flare_width > 0u && output.sizes.flare_height > 0u;
            bool dof = _shaders.depthOfField != null && (output.passes & AgesPostH.AGES_POST_PASS_DEPTH_OF_FIELD) != 0u &&
                       output.sizes.dof_gather_width > 0u && resources.cameraDepthTexture.IsValid();
            bool bloom = _shaders.bloom != null && (output.passes & AgesPostH.AGES_POST_PASS_BLOOM) != 0u &&
                         output.sizes.bloom_fft_width > 0u && output.sizes.bloom_fft_height > 0u;
            if (!expose && !local && !flares && !dof && !bloom) return;
            _constants[0] = constants;
            view.constants.SetData(_constants);

            var original = resources.activeColorTexture;
            var color = original;
            if (dof) color = RecordDepthOfField(renderGraph, color, resources.cameraDepthTexture, view, input, output, settings.depth_of_field);
            if (expose || local) color = RecordExposure(renderGraph, color, view, input, output, expose, local);
            if (bloom) color = RecordBloom(renderGraph, color, view, input, output);
            if (flares)
                _flares.Record(renderGraph, color, view.constants,
                    (int)output.sizes.flare_width, (int)output.sizes.flare_height);
            if (!color.Equals(original)) resources.cameraColor = color;
        }

        static TextureDesc ComputeTexture(RenderGraph renderGraph, TextureHandle like, string name, int width, int height)
        {
            var desc = renderGraph.GetTextureDesc(like);
            desc.name = name;
            desc.format = GraphicsFormat.R16G16B16A16_SFloat;
            desc.enableRandomWrite = true;
            desc.msaaSamples = MSAASamples.None;
            desc.clearBuffer = false;
            desc.filterMode = FilterMode.Bilinear;
            desc.wrapMode = TextureWrapMode.Clamp;
            if (width > 0)
            {
                desc.sizeMode = TextureSizeMode.Explicit;
                desc.width = width;
                desc.height = height;
            }
            return desc;
        }

        TextureHandle RecordDepthOfField(RenderGraph renderGraph, TextureHandle source, TextureHandle depth, PostView view,
            in AgesPostFrameInput input, in AgesPostFrameOutput output, in AgesPostDofSettings dofSettings)
        {
            var sizes = output.sizes;
            int gw = (int)sizes.dof_gather_width, gh = (int)sizes.dof_gather_height;
            // The lists are always sized (the selection kernel may write them); the draw runs only when the library asked for scatter.
            int listSprites = _scatterMaterial != null ? (int)sizes.dof_max_scatter_sprites : 0;
            int sprites = (output.passes & AgesPostH.AGES_POST_PASS_DOF_SCATTER) != 0u ? listSprites : 0;
            view.EnsureDepthOfField((int)(sizes.dof_tile_width * sizes.dof_tile_height), listSprites,
                (int)Mathf.Max(sizes.dof_bokeh_lut_size, 32u));
            float tanHalf = input.horizontal_fov > 0f ? Mathf.Tan(0.5f * input.horizontal_fov) : 0f;
            var lens = AgesPostLensGeometry.Compute(dofSettings.focal_distance_m, dofSettings.fstop, dofSettings.sensor_width_mm,
                dofSettings.squeeze_factor, dofSettings.aspect_ratio_scalar, tanHalf, input.view_width, input.view_height);
            var target = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofColor", 0, 0));
            using (var builder = renderGraph.AddUnsafePass<PassData>("AGES Post Depth Of Field", out var data))
            {
                data.pass = this;
                data.view = view;
                data.source = source;
                data.depth = depth;
                data.target = target;
                data.width = (int)input.view_width;
                data.height = (int)input.view_height;
                data.gatherWidth = gw;
                data.gatherHeight = gh;
                data.tileWidth = (int)sizes.dof_tile_width;
                data.tileHeight = (int)sizes.dof_tile_height;
                data.maxSprites = sprites;
                data.lens = lens.LensVector;
                data.lens2 = lens.FocusVector;
                data.gather = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofGather", gw, gh));
                data.gather2 = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofGather2", gw, gh));
                data.hole = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofHole", gw, gh));
                data.occlusion = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofOcclusion", gw, gh));
                data.scatterFg = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofScatterFg", gw, gh));
                data.scatterBg = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofScatterBg", gw, gh));
                data.background = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofBackground", gw, gh));
                data.foreground = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofForeground", gw, gh));
                data.background2 = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofBackground2", gw, gh));
                data.foreground2 = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostDofForeground2", gw, gh));
                builder.UseTexture(source);
                builder.UseTexture(depth);
                builder.UseTexture(target, AccessFlags.Write);
                builder.UseTexture(data.gather, AccessFlags.ReadWrite);
                builder.UseTexture(data.background, AccessFlags.ReadWrite);
                builder.UseTexture(data.foreground, AccessFlags.ReadWrite);
                builder.UseTexture(data.background2, AccessFlags.ReadWrite);
                builder.UseTexture(data.gather2, AccessFlags.ReadWrite);
                builder.UseTexture(data.scatterFg, AccessFlags.ReadWrite);
                builder.UseTexture(data.hole, AccessFlags.ReadWrite);
                builder.UseTexture(data.occlusion, AccessFlags.ReadWrite);
                builder.UseTexture(data.scatterBg, AccessFlags.ReadWrite);
                builder.UseTexture(data.foreground2, AccessFlags.ReadWrite);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                    d.pass.ExecuteDepthOfField(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
            }
            return target;
        }

        void ExecuteDepthOfField(PassData d, CommandBuffer cmd)
        {
            AgesPostCompute.Run(cmd, new AgesPostCompute.DepthOfField
            {
                shader = _shaders.depthOfField,
                scatterMaterial = _scatterMaterial,
                constants = d.view.constants, tiles = d.view.tiles, tilesDilated = d.view.tilesDilated,
                scatterCount = d.view.scatterCount, scatterArgs = d.view.scatterArgs,
                scatterFgList = d.view.scatterFgList, scatterBgList = d.view.scatterBgList,
                bokehPos = d.view.bokehPos, bokehEdge = d.view.bokehEdge,
                source = d.source, depth = d.depth, gather = d.gather, gather2 = d.gather2, background = d.background,
                foreground = d.foreground, background2 = d.background2, foreground2 = d.foreground2,
                scatterFg = d.scatterFg, scatterBg = d.scatterBg, hole = d.hole, occlusion = d.occlusion,
                occlusionTexture = (Texture)d.occlusion, target = d.target,
                maxSprites = d.maxSprites, lens = d.lens, lens2 = d.lens2,
                width = d.width, height = d.height, gatherWidth = d.gatherWidth, gatherHeight = d.gatherHeight,
                tileWidth = d.tileWidth, tileHeight = d.tileHeight,
            });
        }

        TextureHandle RecordBloom(RenderGraph renderGraph, TextureHandle source, PostView view,
            in AgesPostFrameInput input, in AgesPostFrameOutput output)
        {
            int fw = (int)output.sizes.bloom_fft_width, fh = (int)output.sizes.bloom_fft_height;
            view.EnsureBloom(fw, fh);
            var target = renderGraph.CreateTexture(ComputeTexture(renderGraph, source, "AgesPostBloomColor", 0, 0));
            using (var builder = renderGraph.AddUnsafePass<PassData>("AGES Post Convolution Bloom", out var data))
            {
                data.pass = this;
                data.view = view;
                data.source = source;
                data.target = target;
                data.width = (int)input.view_width;
                data.height = (int)input.view_height;
                data.fftWidth = fw;
                data.fftHeight = fh;
                data.rebuildKernel = !view.kernelValid || (output.dirty & (AgesPostH.AGES_POST_DIRTY_BLOOM_KERNEL | AgesPostH.AGES_POST_DIRTY_RESOURCES)) != 0u;
                data.kernelTexture = PostSettingsBuilder.KernelTexture;
                data.dirtTexture = PostSettingsBuilder.DirtTexture;
                view.kernelValid = true;
                builder.UseTexture(source);
                builder.UseTexture(target, AccessFlags.Write);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                    d.pass.ExecuteBloom(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
            }
            return target;
        }

        void ExecuteBloom(PassData d, CommandBuffer cmd)
        {
            AgesPostCompute.Run(cmd, new AgesPostCompute.Bloom
            {
                shader = _shaders.bloom,
                constants = d.view.constants, spectrum = d.view.spectrum, kernelSpectrum = d.view.kernelSpectrum,
                stats = d.view.bloomStats, source = d.source, target = d.target,
                kernelTexture = d.kernelTexture, dirtTexture = d.dirtTexture,
                width = d.width, height = d.height, fftWidth = d.fftWidth, fftHeight = d.fftHeight,
                rebuildKernel = d.rebuildKernel,
            });
        }

        TextureHandle RecordExposure(RenderGraph renderGraph, TextureHandle source, PostView view,
            in AgesPostFrameInput input, in AgesPostFrameOutput output, bool expose, bool local)
        {
            var sizes = output.sizes;
            int gridCount = local ? (int)(sizes.grid_width * sizes.grid_height * sizes.grid_depth) * 2 : 0;
            int blurredWidth = local ? (int)sizes.blurred_width : 0;
            int blurredHeight = local ? (int)sizes.blurred_height : 0;
            view.EnsureLocal(gridCount, blurredWidth * blurredHeight * 2);
            // Without the exposure feature nothing writes the buffer: scale 1, compensation 1.
            if (!expose) view.exposure.SetData(new[] { 1f, 1f, 0f, 1f });

            var textureDesc = renderGraph.GetTextureDesc(source);
            textureDesc.name = "AgesPostColor";
            textureDesc.format = GraphicsFormat.R16G16B16A16_SFloat;
            textureDesc.enableRandomWrite = true;
            textureDesc.msaaSamples = MSAASamples.None;
            textureDesc.clearBuffer = false;
            var target = renderGraph.CreateTexture(textureDesc);

            using (var builder = renderGraph.AddUnsafePass<PassData>("AGES Post Exposure", out var data))
            {
                data.pass = this;
                data.view = view;
                data.source = source;
                data.target = target;
                data.width = (int)input.view_width;
                data.height = (int)input.view_height;
                data.expose = expose;
                data.histogram = (output.passes & AgesPostH.AGES_POST_PASS_HISTOGRAM) != 0u;
                data.local = local;
                data.gridCount = gridCount;
                data.blurredWidth = blurredWidth;
                data.blurredHeight = blurredHeight;
                builder.UseTexture(source);
                builder.UseTexture(target, AccessFlags.Write);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                    d.pass.Execute(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
            }
            return target;
        }

        void Execute(PassData d, CommandBuffer cmd)
        {
            var cs = _shaders.exposure;
            int groupsX = (d.width + 7) / 8, groupsY = (d.height + 7) / 8;
            cmd.SetComputeConstantBufferParam(cs, s_Constants, d.view.constants, 0, sizeof(AgesPostGpuConstants));

            if (d.histogram)
            {
                int clear = cs.FindKernel("ClearHistogram");
                cmd.SetComputeBufferParam(cs, clear, s_Histogram, d.view.histogram);
                cmd.DispatchCompute(cs, clear, 1, 1, 1);

                int histogram = cs.FindKernel("Histogram");
                cmd.SetComputeTextureParam(cs, histogram, s_Source, d.source);
                cmd.SetComputeBufferParam(cs, histogram, s_Histogram, d.view.histogram);
                // One sample per 2x2 pixels.
                cmd.DispatchCompute(cs, histogram, (d.width + 15) / 16, (d.height + 15) / 16, 1);
            }

            if (d.expose)
            {
                int adapt = cs.FindKernel("Adapt");
                cmd.SetComputeBufferParam(cs, adapt, s_Histogram, d.view.histogram);
                cmd.SetComputeBufferParam(cs, adapt, s_Exposure, d.view.exposure);
                cmd.DispatchCompute(cs, adapt, 1, 1, 1);
            }

            if (d.local)
            {
                int clearGrid = cs.FindKernel("ClearGrid");
                cmd.SetComputeBufferParam(cs, clearGrid, s_Grid, d.view.grid);
                cmd.DispatchCompute(cs, clearGrid, (d.gridCount + 255) / 256, 1, 1);

                int buildGrid = cs.FindKernel("BuildGrid");
                cmd.SetComputeTextureParam(cs, buildGrid, s_Source, d.source);
                cmd.SetComputeBufferParam(cs, buildGrid, s_Grid, d.view.grid);
                cmd.DispatchCompute(cs, buildGrid, (d.width + 15) / 16, (d.height + 15) / 16, 1);

                int blurX = (d.blurredWidth + 7) / 8, blurY = (d.blurredHeight + 7) / 8;
                int setup = cs.FindKernel("BlurSetup");
                cmd.SetComputeTextureParam(cs, setup, s_Source, d.source);
                cmd.SetComputeBufferParam(cs, setup, s_Blurred, d.view.blurred);
                cmd.DispatchCompute(cs, setup, blurX, blurY, 1);

                int horizontal = cs.FindKernel("BlurX");
                cmd.SetComputeBufferParam(cs, horizontal, s_Blurred, d.view.blurred);
                cmd.DispatchCompute(cs, horizontal, blurX, blurY, 1);

                int vertical = cs.FindKernel("BlurY");
                cmd.SetComputeBufferParam(cs, vertical, s_Blurred, d.view.blurred);
                cmd.DispatchCompute(cs, vertical, blurX, blurY, 1);
            }

            int apply = cs.FindKernel("Apply");
            cmd.SetComputeTextureParam(cs, apply, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, apply, s_Output, d.target);
            cmd.SetComputeBufferParam(cs, apply, s_Exposure, d.view.exposure);
            cmd.SetComputeBufferParam(cs, apply, s_Grid, d.view.grid);
            cmd.SetComputeBufferParam(cs, apply, s_Blurred, d.view.blurred);
            cmd.DispatchCompute(cs, apply, groupsX, groupsY, 1);

            if (d.expose) cmd.RequestAsyncReadback(d.view.exposure, d.view.onReadback);
        }
    }
}
