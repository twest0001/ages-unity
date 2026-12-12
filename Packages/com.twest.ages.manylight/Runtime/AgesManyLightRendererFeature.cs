// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Schedules the many-lights passes for each camera of a URP Deferred or
// Deferred+ renderer, after the deferred lights and before transparents:
// light lists, classification, sampling, traces, light history, resolve,
// temporal and spatial denoise, composite.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.ManyLight
{
    [DisallowMultipleRendererFeature("AGES Many Lights")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.manylight/Editor/Icons/AgesManylightAsset.png")]
    public sealed class AgesManyLightRendererFeature : ScriptableRendererFeature
    {
        public AgesManyLightQuality quality = new AgesManyLightQuality();

        [Header("Shaders (filled in by the editor)")]
        public ComputeShader lightCells;
        public ComputeShader classify;
        public ComputeShader sampleLights;
        public ComputeShader traceScreen;
        public ComputeShader traceRays;
        public ComputeShader lightHistory;
        public ComputeShader resolve;
        public ComputeShader temporal;
        public ComputeShader spatial;
        public Shader composite;

        ManyLightPass _pass;
        AgesManyLightManagedSource _managed;

        /// <summary>Shown instead of the lighting (not saved).</summary>
        public static AgesManyLightDebugView DebugView { get; set; }

        /// <summary>The last camera that ran the passes.</summary>
        public static AgesManyLightStats Stats { get; private set; }

        public override void Create()
        {
#if UNITY_EDITOR
            FindShaders();
#endif
            Dispose(true);
            _managed = new AgesManyLightManagedSource();
            _pass = new ManyLightPass(this) { renderPassEvent = RenderPassEvent.AfterRenderingDeferredLights };
        }

#if UNITY_EDITOR
        void FindShaders()
        {
            const string unity = "Packages/com.twest.ages.manylight/Shaders/Unity/";
            const string own = unity + "Resources/AgesManyLight/";
            void Find<T>(ref T field, string path) where T : Object
            {
                if (field == null) field = UnityEditor.AssetDatabase.LoadAssetAtPath<T>(path);
            }
            Find(ref lightCells, own + "AgesMLLightCells.compute");
            Find(ref classify, own + "AgesMLClassify.compute");
            Find(ref sampleLights, unity + "AgesMLSampleLights.compute");
            Find(ref traceScreen, own + "AgesMLTraceScreen.compute");
            Find(ref traceRays, own + "AgesMLTraceRays.compute");
            Find(ref lightHistory, unity + "AgesMLLightHistory.compute");
            Find(ref resolve, unity + "AgesMLResolve.compute");
            Find(ref temporal, own + "AgesMLTemporal.compute");
            Find(ref spatial, own + "AgesMLSpatial.compute");
            Find(ref composite, own + "AgesMLComposite.shader");
        }
#endif

        bool Ready => lightCells && classify && sampleLights && traceScreen && lightHistory && resolve && temporal &&
                      spatial && composite && AgesGraphics.CanRun("Many Lights");

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var camera = renderingData.cameraData;
            if (_pass == null || !Ready || camera.cameraType == CameraType.Preview ||
                camera.cameraType == CameraType.Reflection || camera.renderType != CameraRenderType.Base)
                return;
            _pass.ConfigureInput(ScriptableRenderPassInput.Depth | ScriptableRenderPassInput.Normal |
                                 ScriptableRenderPassInput.Motion);
            renderer.EnqueuePass(_pass);
        }

        protected override void Dispose(bool disposing)
        {
            _pass?.Dispose();
            _pass = null;
            _managed?.Dispose();
            _managed = null;
        }

        sealed class ManyLightPass : ScriptableRenderPass
        {
            readonly AgesManyLightRendererFeature _feature;
            readonly Dictionary<EntityId, AgesManyLightResources> _cameras = new Dictionary<EntityId, AgesManyLightResources>();
            readonly AgesManyLightGpuConstants[] _upload = new AgesManyLightGpuConstants[1];
            readonly uint[] _zero = { 0u };
            readonly uint[] _noGroups = { 0u, 1u, 1u, 0u };
            RayTracingAccelerationStructure _accel;
            Material _material;

            public ManyLightPass(AgesManyLightRendererFeature feature) => _feature = feature;

            sealed class PassData
            {
                public ManyLightPass pass;
                public AgesManyLightResources res;
                public AgesManyLightFrame frame;
                public Vector3 cameraPosition;
                public TextureHandle depth, gbuffer0, gbuffer1, gbuffer2, motion, color;
            }

            public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
            {
                var resources = frameData.Get<UniversalResourceData>();
                var cameraData = frameData.Get<UniversalCameraData>();
                var gbuffer = resources.gBuffer;
                if (gbuffer == null || gbuffer.Length < 3 || !gbuffer[2].IsValid())
                    return; // not a deferred renderer
                if (!resources.motionVectorColor.IsValid() || !resources.cameraDepthTexture.IsValid())
                    return;

                var camera = cameraData.camera;
                int width = cameraData.cameraTargetDescriptor.width;
                int height = cameraData.cameraTargetDescriptor.height;
                var source = AgesManyLightFrames.Source;
#if AGES_MANYLIGHT_NATIVE
                if (source is AgesManyLightNativeSource native) native.Quality = _feature.quality;
#endif
                if (source == null)
                {
                    _feature._managed.Quality = _feature.quality;
                    source = _feature._managed;
                }
                if (!source.TryBuildFrame(camera, width, height, out var frame))
                    return;

                var id = camera.GetEntityId();
                if (!_cameras.TryGetValue(id, out var res) || !res.Matches(frame.constants))
                {
                    res?.Dispose();
                    _cameras[id] = res = new AgesManyLightResources(frame.constants);
                    frame.resetHistory = true;
                    frame.constants.counts.z &= ~AgesManyLightGpuConstants.HistoryValid;
                }

                Stats = new AgesManyLightStats
                {
                    camera = camera.name,
                    lightsInView = frame.constants.counts.x,
                    viewSize = res.viewSize,
                    sampleSize = res.sampleSize,
                    grid = res.grid,
                    bufferBytes = res.Bytes,
                    hardwareRays = frame.constants.Has(AgesManyLightGpuConstants.FeatureHardwareRays),
                    historyValid = !frame.resetHistory,
                    renderedFrame = Time.frameCount,
                };

                using var builder = renderGraph.AddUnsafePass<PassData>("AGES Many Lights", out var data);
                data.pass = this;
                data.res = res;
                data.frame = frame;
                data.cameraPosition = camera.transform.position;
                data.depth = resources.cameraDepthTexture;
                data.gbuffer0 = gbuffer[0];
                data.gbuffer1 = gbuffer[1];
                data.gbuffer2 = gbuffer[2];
                data.motion = resources.motionVectorColor;
                data.color = resources.activeColorTexture;
                builder.UseTexture(data.depth);
                builder.UseTexture(data.gbuffer0);
                builder.UseTexture(data.gbuffer1);
                builder.UseTexture(data.gbuffer2);
                builder.UseTexture(data.motion);
                builder.UseTexture(data.color, AccessFlags.ReadWrite);
                builder.AllowPassCulling(false);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                    d.pass.Run(CommandBufferHelpers.GetNativeCommandBuffer(context.cmd), d));
            }

            static int Id(string name) => Shader.PropertyToID(name);

            static int Groups(int size, int group = 8) => Mathf.Max((size + group - 1) / group, 1);

            void Constants(CommandBuffer cmd, ComputeShader shader, AgesManyLightResources res) =>
                cmd.SetComputeConstantBufferParam(shader, Id("AgesManyLightConstants"), res.constants, 0,
                                                  AgesManyLightGpuConstants.Size);

            static void Tex(CommandBuffer cmd, ComputeShader s, int k, string name, RenderTargetIdentifier t) =>
                cmd.SetComputeTextureParam(s, k, Id(name), t);

            static void Buf(CommandBuffer cmd, ComputeShader s, int k, string name, GraphicsBuffer b) =>
                cmd.SetComputeBufferParam(s, k, Id(name), b);

            static void Int2(CommandBuffer cmd, ComputeShader s, string name, int x, int y) =>
                cmd.SetComputeIntParams(s, Id(name), x, y);

            static void Surface(CommandBuffer cmd, ComputeShader s, int k, PassData d)
            {
                Tex(cmd, s, k, "_CameraDepthTexture", d.depth);
                Tex(cmd, s, k, "_GBuffer0", d.gbuffer0);
                Tex(cmd, s, k, "_GBuffer1", d.gbuffer1);
                Tex(cmd, s, k, "_GBuffer2", d.gbuffer2);
            }

            void Run(CommandBuffer cmd, PassData d)
            {
                var res = d.res;
                var c = d.frame.constants;
                int cur = res.frame & 1, prev = cur ^ 1;
                if (d.frame.resetHistory || !res.cleared) res.ClearHashes();

                _upload[0] = c;
                cmd.SetBufferData(res.constants, _upload);
                LightLists(cmd, d);
                Classify(cmd, d, cur, prev);
                Sample(cmd, d, prev);
                if (c.Has(AgesManyLightGpuConstants.FeatureScreenTraces))
                    Trace(cmd, d, _feature.traceScreen, "AgesMLTraceScreen");
                if (c.Has(AgesManyLightGpuConstants.FeatureHardwareRays) && _feature.traceRays != null)
                    Trace(cmd, d, _feature.traceRays, "AgesMLTraceRayQuery");
                LightHistory(cmd, d, cur);
                Resolve(cmd, d);
                Denoise(cmd, d, cur, prev);
                Composite(cmd, d);
                res.frame++;
            }

            void LightLists(CommandBuffer cmd, PassData d)
            {
                var s = _feature.lightCells;
                var res = d.res;
                var c = d.frame.constants;
                const int block = AgesManyLightResources.CoarseBlock;
                Constants(cmd, s, res);
                var coarse = new Vector4(res.coarseGrid.x, res.coarseGrid.y, res.coarseGrid.z, res.coarseCellWords);
                cmd.SetComputeVectorParam(s, Id("_AgesMLCullCoarseGrid"), coarse);
                cmd.SetComputeIntParam(s, Id("_AgesMLCullFineSlices"), res.grid.z);
                cmd.SetComputeIntParam(s, Id("_AgesMLCullBlock"), block);

                int k = s.FindKernel("AgesMLCullCoarse");
                cmd.SetComputeVectorParam(s, Id("_AgesMLCullGrid"), coarse);
                cmd.SetComputeVectorParam(s, Id("_AgesMLCullZ"), new Vector4(c.gridZ.x * block, c.gridZ.y, c.gridZ.z,
                                                                             AgesManyLightResources.CoarseMaxLights));
                cmd.SetComputeIntParam(s, Id("_AgesMLCullSliceStep"), block);
                Buf(cmd, s, k, "_AgesMLLights", d.frame.lights);
                Buf(cmd, s, k, "_AgesMLOutCells", res.coarseCells);
                cmd.DispatchCompute(s, k, Groups(res.coarseGrid.x * res.coarseGrid.y * res.coarseGrid.z, 64), 1, 1);

                k = s.FindKernel("AgesMLCullFine");
                cmd.SetComputeVectorParam(s, Id("_AgesMLCullGrid"), new Vector4(res.grid.x, res.grid.y, res.grid.z, res.cellWords));
                cmd.SetComputeVectorParam(s, Id("_AgesMLCullZ"), c.gridZ);
                cmd.SetComputeIntParam(s, Id("_AgesMLCullSliceStep"), 1);
                Buf(cmd, s, k, "_AgesMLLights", d.frame.lights);
                Buf(cmd, s, k, "_AgesMLCoarseCells", res.coarseCells);
                Buf(cmd, s, k, "_AgesMLOutCells", res.cells);
                cmd.DispatchCompute(s, k, Groups(res.grid.x * res.grid.y * res.grid.z, 64), 1, 1);
            }

            // The codec both the classification and the sampler use:
            // shift = floor(log2(65535 / size)).
            static void HistoryCodec(CommandBuffer cmd, ComputeShader s, Vector2Int size)
            {
                int sx = Mathf.FloorToInt(Mathf.Log(65535 / size.x, 2f) + 1e-4f);
                int sy = Mathf.FloorToInt(Mathf.Log(65535 / size.y, 2f) + 1e-4f);
                Int2(cmd, s, "_AgesMLHistoryCoordShift", sx, sy);
                cmd.SetComputeVectorParam(s, Id("_AgesMLHistorySubPixelGrid"),
                                          new Vector4(1 << sx, 1 << sy, 1f / (1 << sx), 1f / (1 << sy)));
                cmd.SetComputeVectorParam(s, Id("_AgesMLHistoryBufferSize"),
                                          new Vector4(size.x, size.y, 1f / size.x, 1f / size.y));
            }

            void Classify(CommandBuffer cmd, PassData d, int cur, int prev)
            {
                var s = _feature.classify;
                var res = d.res;
                var c = d.frame.constants;
                Constants(cmd, s, res);
                Int2(cmd, s, "_AgesMLViewSize", res.viewSize.x, res.viewSize.y);
                Int2(cmd, s, "_AgesMLDownsampledSize", res.downsampledSize.x, res.downsampledSize.y);
                Int2(cmd, s, "_AgesMLTileCount", res.tiles.x, res.tiles.y);
                Int2(cmd, s, "_AgesMLDownsample", c.sampleLayout.x, c.sampleLayout.y);
                cmd.SetComputeIntParam(s, Id("_AgesMLStateFrameIndex"), c.counts.y);
                cmd.SetComputeIntParam(s, Id("_AgesMLHistoryValid"), d.frame.resetHistory ? 0 : 1);
                cmd.SetComputeFloatParam(s, Id("_AgesMLHistoryDistanceThreshold"), c.temporal.w);
                HistoryCodec(cmd, s, res.viewSize);

                int k = s.FindKernel("AgesMLDownsample");
                Surface(cmd, s, k, d);
                Tex(cmd, s, k, "_AgesMLOutDownsampledDepth", res.downsampledDepth);
                Tex(cmd, s, k, "_AgesMLOutDownsampledNormal", res.downsampledNormal);
                cmd.DispatchCompute(s, k, Groups(res.downsampledSize.x), Groups(res.downsampledSize.y), 1);

                k = s.FindKernel("AgesMLClassify");
                Surface(cmd, s, k, d);
                Tex(cmd, s, k, "_AgesMLMotionTexture", d.motion);
                Tex(cmd, s, k, "_AgesMLDepthHistory", res.depthHistory[prev]);
                Tex(cmd, s, k, "_AgesMLFrameCountHistory", res.frameCount[prev]);
                Tex(cmd, s, k, "_AgesMLOutTileMask", res.tileMask);
                Tex(cmd, s, k, "_AgesMLOutPackedPixel", res.packedPixel);
                Tex(cmd, s, k, "_AgesMLOutHistoryCoord", res.historyCoord);
                Tex(cmd, s, k, "_AgesMLOutDepthHistory", res.depthHistory[cur]);
                cmd.DispatchCompute(s, k, res.tiles.x, res.tiles.y, 1);
            }

            void Sample(CommandBuffer cmd, PassData d, int prev)
            {
                var s = _feature.sampleLights;
                var res = d.res;
                Constants(cmd, s, res);
                int k = s.FindKernel("SampleLights");
                Surface(cmd, s, k, d);
                Buf(cmd, s, k, "_AgesMLLights", d.frame.lights);
                Buf(cmd, s, k, "_AgesMLCells", res.cells);
                Buf(cmd, s, k, "_AgesMLPrevIndex", d.frame.prevIndex);
                Buf(cmd, s, k, "_AgesMLPowerRatio", d.frame.powerRatio);
                Buf(cmd, s, k, "_AgesMLVisibleHashPrev", res.visibleHashFiltered[prev]);
                Buf(cmd, s, k, "_AgesMLHiddenHashPrev", res.hiddenHashFiltered[prev]);
                Tex(cmd, s, k, "_AgesMLPackedPixel", res.packedPixel);
                Tex(cmd, s, k, "_AgesMLHistoryCoord", res.historyCoord);
                Tex(cmd, s, k, "_AgesMLTileMask", res.tileMask);
                Tex(cmd, s, k, "_AgesMLSamples", res.samples);
                Tex(cmd, s, k, "_AgesMLSampleRays", res.sampleRays);
                cmd.DispatchCompute(s, k, Groups(res.downsampledSize.x), Groups(res.downsampledSize.y), 1);
            }

            // Compacts the unfinished samples with the screen-trace file's
            // kernels, then runs one tracer over them.
            void Trace(CommandBuffer cmd, PassData d, ComputeShader tracer, string kernel)
            {
                var res = d.res;
                var c = d.frame.constants;
                var compact = _feature.traceScreen;

                void Params(ComputeShader s)
                {
                    Constants(cmd, s, res);
                    Int2(cmd, s, "_AgesMLSampleSize", res.sampleSize.x, res.sampleSize.y);
                    Int2(cmd, s, "_AgesMLSampleLayout", c.sampleLayout.z, c.sampleLayout.w);
                    Int2(cmd, s, "_AgesMLViewSize", res.viewSize.x, res.viewSize.y);
                    cmd.SetComputeIntParam(s, Id("_AgesMLStateFrameIndex"), c.counts.y);
                    cmd.SetComputeIntParam(s, Id("_AgesMLTraceIterations"), (int)c.screenTrace.x);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLTraceMaxDistance"), c.screenTrace.y);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLTraceThickness"), c.screenTrace.z);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLTraceNormalBias"), c.screenTrace.w);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLMinNormalBias"), 0.0001f);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLRayBias"), _feature.quality.rayBias);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLRayNormalBias"), _feature.quality.rayNormalBias);
                    cmd.SetComputeFloatParam(s, Id("_AgesMLRayPullbackBias"), _feature.quality.rayPullbackBias);
                }

                cmd.SetBufferData(res.traceCounter, _zero);
                cmd.SetBufferData(res.traceArgs, _noGroups);
                Params(compact);
                int k = compact.FindKernel("AgesMLCompactTraces");
                Tex(cmd, compact, k, "_AgesMLSampleRays", res.sampleRays);
                Buf(cmd, compact, k, "_AgesMLOutTraceList", res.traceList);
                Buf(cmd, compact, k, "_AgesMLOutTraceCounter", res.traceCounter);
                cmd.DispatchCompute(compact, k, Groups(res.sampleSize.x), Groups(res.sampleSize.y), 1);
                k = compact.FindKernel("AgesMLInitTraceArgs");
                Buf(cmd, compact, k, "_AgesMLOutTraceCounter", res.traceCounter);
                Buf(cmd, compact, k, "_AgesMLOutTraceArgs", res.traceArgs);
                cmd.DispatchCompute(compact, k, 1, 1, 1);

                Params(tracer);
                k = tracer.FindKernel(kernel);
                Surface(cmd, tracer, k, d);
                Buf(cmd, tracer, k, "_AgesMLLights", d.frame.lights);
                Buf(cmd, tracer, k, "_AgesMLTraceList", res.traceList);
                Buf(cmd, tracer, k, "_AgesMLTraceCount", res.traceCounter);
                Tex(cmd, tracer, k, "_AgesMLSamples", res.samples);
                Tex(cmd, tracer, k, "_AgesMLSampleRays", res.sampleRays);
                if (tracer == _feature.traceRays)
                {
                    _accel ??= new RayTracingAccelerationStructure(new RayTracingAccelerationStructure.Settings
                    {
                        managementMode = RayTracingAccelerationStructure.ManagementMode.Automatic,
                        rayTracingModeMask = RayTracingAccelerationStructure.RayTracingModeMask.Everything,
                        layerMask = ~0,
                    });
                    cmd.BuildRayTracingAccelerationStructure(_accel);
                    cmd.SetRayTracingAccelerationStructure(tracer, k, Id("_AgesMLAccelStruct"), _accel);
                    cmd.SetComputeVectorParam(tracer, Id("_AgesMLCameraPosition"), d.cameraPosition);
                }
                cmd.DispatchCompute(tracer, k, res.traceArgs, 0);
            }

            void LightHistory(CommandBuffer cmd, PassData d, int cur)
            {
                var s = _feature.lightHistory;
                var res = d.res;
                Constants(cmd, s, res);
                int k = s.FindKernel("UpdateLightHash");
                Tex(cmd, s, k, "_AgesMLSamples", res.samples);
                Buf(cmd, s, k, "_AgesMLVisibleHash", res.visibleHash);
                Buf(cmd, s, k, "_AgesMLHiddenHash", res.hiddenHash);
                cmd.DispatchCompute(s, k, res.tiles.x, res.tiles.y, 1);

                k = s.FindKernel("FilterLightHash");
                Buf(cmd, s, k, "_AgesMLVisibleHashIn", res.visibleHash);
                Buf(cmd, s, k, "_AgesMLHiddenHashIn", res.hiddenHash);
                Buf(cmd, s, k, "_AgesMLVisibleHashFiltered", res.visibleHashFiltered[cur]);
                Buf(cmd, s, k, "_AgesMLHiddenHashFiltered", res.hiddenHashFiltered[cur]);
                cmd.DispatchCompute(s, k, Groups(res.tiles.x), Groups(res.tiles.y), 1);
            }

            void Resolve(CommandBuffer cmd, PassData d)
            {
                var s = _feature.resolve;
                var res = d.res;
                Constants(cmd, s, res);
                int k = s.FindKernel("Resolve");
                Surface(cmd, s, k, d);
                Buf(cmd, s, k, "_AgesMLLights", d.frame.lights);
                Tex(cmd, s, k, "_AgesMLSamples", res.samples);
                Tex(cmd, s, k, "_AgesMLPackedPixel", res.packedPixel);
                Tex(cmd, s, k, "_AgesMLDiffuse", res.diffuse);
                Tex(cmd, s, k, "_AgesMLSpecular", res.specular);
                Tex(cmd, s, k, "_AgesMLConfidence", res.confidence);
                cmd.DispatchCompute(s, k, Groups(res.viewSize.x), Groups(res.viewSize.y), 1);
            }

            void Denoise(CommandBuffer cmd, PassData d, int cur, int prev)
            {
                var res = d.res;
                var c = d.frame.constants;
                var s = _feature.temporal;
                Constants(cmd, s, res);
                Int2(cmd, s, "_AgesMLViewSize", res.viewSize.x, res.viewSize.y);
                Int2(cmd, s, "_AgesMLTileCount", res.tiles.x, res.tiles.y);
                cmd.SetComputeIntParam(s, Id("_AgesMLStateFrameIndex"), c.counts.y);
                HistoryCodec(cmd, s, res.viewSize);
                // sampling.w is this frame's pre-exposure, shading.z the one the history was written with.
                cmd.SetComputeFloatParam(s, Id("_AgesMLPreExposureCorrection"), c.sampling.w / Mathf.Max(c.shading.z, 1e-6f));
                cmd.SetComputeFloatParam(s, Id("_AgesMLMinFramesForHistoryMiss"), c.temporal.x);
                cmd.SetComputeFloatParam(s, Id("_AgesMLMaxFramesAccumulated"), c.temporal.y);
                cmd.SetComputeFloatParam(s, Id("_AgesMLNeighborhoodClampScale"), c.temporal.z);
                cmd.SetComputeVectorParam(s, Id("_AgesMLQuantizationError"), new Vector4(1f / 64f, 1f / 64f, 1f / 32f, 0f));

                foreach (var name in new[] { "AgesMLClearTemporal", "AgesMLDenoiseTemporal" })
                {
                    int k = s.FindKernel(name);
                    Tex(cmd, s, k, "_AgesMLTileMask", res.tileMask);
                    Tex(cmd, s, k, "_AgesMLOutDiffuse", res.diffuseHistory[cur]);
                    Tex(cmd, s, k, "_AgesMLOutSpecular", res.specularHistory[cur]);
                    Tex(cmd, s, k, "_AgesMLOutMoments", res.moments[cur]);
                    Tex(cmd, s, k, "_AgesMLOutFrameCount", res.frameCount[cur]);
                    Tex(cmd, s, k, "_AgesMLOutHistoryConfidence", res.historyConfidence);
                    if (name == "AgesMLDenoiseTemporal")
                    {
                        Tex(cmd, s, k, "_AgesMLDiffuse", res.diffuse);
                        Tex(cmd, s, k, "_AgesMLSpecular", res.specular);
                        Tex(cmd, s, k, "_AgesMLConfidence", res.confidence);
                        Tex(cmd, s, k, "_AgesMLDiffuseHistory", res.diffuseHistory[prev]);
                        Tex(cmd, s, k, "_AgesMLSpecularHistory", res.specularHistory[prev]);
                        Tex(cmd, s, k, "_AgesMLMomentsHistory", res.moments[prev]);
                        Tex(cmd, s, k, "_AgesMLFrameCountHistory", res.frameCount[prev]);
                        Tex(cmd, s, k, "_AgesMLHistoryCoord", res.historyCoord);
                        Tex(cmd, s, k, "_AgesMLPackedPixel", res.packedPixel);
                    }
                    cmd.DispatchCompute(s, k, res.tiles.x, res.tiles.y, 1);
                }

                s = _feature.spatial;
                Constants(cmd, s, res);
                Int2(cmd, s, "_AgesMLViewSize", res.viewSize.x, res.viewSize.y);
                Int2(cmd, s, "_AgesMLTileCount", res.tiles.x, res.tiles.y);
                cmd.SetComputeIntParam(s, Id("_AgesMLStateFrameIndex"), c.counts.y);
                cmd.SetComputeIntParam(s, Id("_AgesMLSpatialEnabled"), c.Has(AgesManyLightGpuConstants.FeatureSpatial) ? 1 : 0);
                cmd.SetComputeIntParam(s, Id("_AgesMLSpatialNumSamples"), (int)c.spatial.z);
                cmd.SetComputeFloatParam(s, Id("_AgesMLMaxFramesAccumulated"), c.temporal.y);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialDepthWeightScale"), c.spatial.x);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialKernelRadius"), c.spatial.y);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialMaxDisocclusionFrames"), c.spatial.w);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialDiffuseVarianceScale"), c.spatial2.x);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialSpecularVarianceScale"), c.spatial2.y);
                cmd.SetComputeFloatParam(s, Id("_AgesMLSpatialHistoryStdDevThreshold"), c.spatial2.z);
                int spatialKernel = s.FindKernel("AgesMLDenoiseSpatial");
                Surface(cmd, s, spatialKernel, d);
                Tex(cmd, s, spatialKernel, "_AgesMLTileMask", res.tileMask);
                Tex(cmd, s, spatialKernel, "_AgesMLDiffuse", res.diffuseHistory[cur]);
                Tex(cmd, s, spatialKernel, "_AgesMLSpecular", res.specularHistory[cur]);
                Tex(cmd, s, spatialKernel, "_AgesMLMoments", res.moments[cur]);
                Tex(cmd, s, spatialKernel, "_AgesMLFrameCount", res.frameCount[cur]);
                Tex(cmd, s, spatialKernel, "_AgesMLHistoryConfidence", res.historyConfidence);
                Tex(cmd, s, spatialKernel, "_AgesMLConfidence", res.confidence);
                Tex(cmd, s, spatialKernel, "_AgesMLOutDiffuse", res.filteredDiffuse);
                Tex(cmd, s, spatialKernel, "_AgesMLOutSpecular", res.filteredSpecular);
                cmd.DispatchCompute(s, spatialKernel, res.tiles.x, res.tiles.y, 1);
            }

            void Composite(CommandBuffer cmd, PassData d)
            {
                if (_material == null) _material = CoreUtils.CreateEngineMaterial(_feature.composite);
                cmd.SetGlobalConstantBuffer(d.res.constants, Id("AgesManyLightConstants"), 0, AgesManyLightGpuConstants.Size);
                cmd.SetGlobalTexture(Id("_CameraDepthTexture"), d.depth);
                cmd.SetGlobalTexture(Id("_GBuffer0"), d.gbuffer0);
                cmd.SetGlobalTexture(Id("_GBuffer1"), d.gbuffer1);
                cmd.SetGlobalTexture(Id("_GBuffer2"), d.gbuffer2);
                cmd.SetGlobalTexture(Id("_AgesMLFilteredDiffuse"), d.res.filteredDiffuse);
                cmd.SetGlobalTexture(Id("_AgesMLFilteredSpecular"), d.res.filteredSpecular);
                cmd.SetRenderTarget(d.color);
                cmd.DrawProcedural(Matrix4x4.identity, _material, 0, MeshTopology.Triangles, 3, 1);

                if (DebugView == AgesManyLightDebugView.Off) return;
                cmd.SetGlobalInt(Id("_AgesMLDebugView"), (int)DebugView);
                cmd.SetGlobalBuffer(Id("_AgesMLCells"), d.res.cells);
                cmd.SetGlobalTexture(Id("_AgesMLConfidence"), d.res.confidence);
                cmd.SetGlobalTexture(Id("_AgesMLFrameCount"), d.res.frameCount[d.res.frame & 1]);
                cmd.DrawProcedural(Matrix4x4.identity, _material, 1, MeshTopology.Triangles, 3, 1);
            }

            public void Dispose()
            {
                foreach (var res in _cameras.Values) res.Dispose();
                _cameras.Clear();
                _accel?.Dispose();
                _accel = null;
                CoreUtils.Destroy(_material);
            }
        }
    }
}
