// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One VSM frame per camera render, in the order of DESIGN section 4:
// sync, begin_frame, invalidation PRE and POST, light setup, commit, then the
// GPU passes, then end_frame.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;
using AgesVsmLocalLight = Ages.Shadows.Gpu.AgesVsmLocalLight;

namespace Ages.Shadows
{
    public sealed unsafe class AgesShadowFrameDriver : IDisposable
    {
        const int JobThreshold = 64, BatchSize = 8;

        readonly AgesShadowWorld _world;
        readonly AgesVsmFrameContext _ctx = new AgesVsmFrameContext();

        // The sun, if it uses virtual shadow maps, then the local lights.
        NativeArray<AgesVsmViewLight> _pairs = new NativeArray<AgesVsmViewLight>(1 + AgesVsmLocalLight.MaxProjected, Allocator.Persistent);
        int _pairCount;
        readonly AgesVsmLocalLight[] _local = new AgesVsmLocalLight[AgesVsmLocalLight.MaxProjected];
        readonly List<(AgesShadowLight light, int vsmId)> _localLights = new List<(AgesShadowLight, int)>();
        NativeArray<int> _jobStatus = new NativeArray<int>(1, Allocator.Persistent);
        NativeArray<AgesVsmInvalidationItem> _scratch, _preItems, _postItems;
        NativeArray<uint> _constants, _projectionIds, _dynamicBits;
        NativeArray<byte> _projectionRecords;
        NativeArray<AgesVsmNextData> _nextData;
        NativeArray<AgesVsmRasterView> _rasterViews;
        NativeArray<AgesVsmLightBinding> _bindings;
        AgesVsmRasterView[] _rasterViewCopy = new AgesVsmRasterView[16];
        uint _frameNumber;
        uint _resourceGeneration;
        bool _resourcesOk;
        int _swapCount;

        /// <summary>
        /// Take normals from depth where the camera normals don't belong to the visible
        /// surface (virtual geometry writes none). Off only to compare.
        /// </summary>
        public bool NormalFallback { get; set; } = true;

        /// <summary>The last frame of every camera that rendered shadows (destroyed cameras are dropped).</summary>
        public IReadOnlyDictionary<Camera, AgesShadowCameraFrame> Cameras => _cameras;
        readonly Dictionary<Camera, AgesShadowCameraFrame> _cameras = new Dictionary<Camera, AgesShadowCameraFrame>();
        readonly List<Camera> _deadCameras = new List<Camera>();

        // Feedback arrives a few frames late: which camera each recent frame was.
        readonly (uint frame, Camera camera)[] _recent = new (uint, Camera)[64];

        public Camera CameraOfFrame(uint frame)
        {
            var r = _recent[frame % _recent.Length];
            return r.frame == frame && r.camera != null ? r.camera : null;
        }

        void Remember(Camera camera, int width, int height, in AgesVsmFrameInfo info)
        {
            foreach (var c in _cameras.Keys)
                if (c == null) _deadCameras.Add(c);
            foreach (var c in _deadCameras) _cameras.Remove(c);
            _deadCameras.Clear();
            _cameras[camera] = new AgesShadowCameraFrame
            {
                Frame = _frameNumber, Width = width, Height = height, VsmId = LastVsmId,
                ShadowMaps = (int)info.num_full_shadow_maps, RasterViews = (int)info.raster_view_count,
                LocalLights = _localLights.Count,
                PreItems = LastPreItems, PostItems = LastPostItems, Projected = LastProjected,
            };
        }

        /// <summary>The last frame's counts (editor tools and tests).</summary>
        public AgesVsmFrameInfo LastInfo { get; private set; }
        public AgesVsmResourceDesc LastResources { get; private set; }
        public int LastPreItems { get; private set; }
        public int LastPostItems { get; private set; }
        public int LastVsmId { get; private set; } = -1;
        public uint LastBindingFlags { get; private set; }
        /// <summary>True when the last frame wrote the screen shadow texture from the pages.</summary>
        public bool LastProjected { get; private set; }

        /// <summary>The local lights the last frame projected, in the order of the mask's channels.</summary>
        public IReadOnlyList<(AgesShadowLight light, int vsmId)> LocalLights => _localLights;
        /// <summary>The last frame's local shadow factors, one light per channel; valid inside that render graph.</summary>
        public TextureHandle LocalMask { get; private set; }

        /// <summary>Set before <see cref="Run"/>: a page-pipeline view to write into <see cref="DebugOutput"/>.</summary>
        public Gpu.AgesVsmDebugView? DebugView { get; set; }
        public TextureHandle DebugOutput { get; set; }
        /// <summary>True when the last frame wrote <see cref="DebugOutput"/>.</summary>
        public bool LastDebugDrawn { get; private set; }

        public AgesShadowFrameDriver(AgesShadowWorld world)
        {
            _world = world;
#if UNITY_EDITOR
            _frameNumber = (uint)UnityEditor.SessionState.GetInt("Ages.Shadows.Frame", 0);
#endif
        }

        public void Dispose()
        {
            _pairs.Dispose();
            _jobStatus.Dispose();
            Free(ref _scratch); Free(ref _preItems); Free(ref _postItems);
            Free(ref _constants); Free(ref _projectionIds); Free(ref _dynamicBits);
            Free(ref _projectionRecords); Free(ref _nextData); Free(ref _rasterViews); Free(ref _bindings);
        }

        static void Free<T>(ref NativeArray<T> a) where T : unmanaged { if (a.IsCreated) a.Dispose(); }

        // ---- the frame -----------------------------------------------------

        /// <summary>
        /// Runs the CPU side and records the GPU passes for one camera.
        /// <paramref name="sun"/> may be null when only local lights use virtual shadow
        /// maps; <paramref name="locals"/> holds at most four. Returns true when
        /// <paramref name="output"/> holds the shadow factor of the sun.
        /// </summary>
        public bool Run(RenderGraph rg, UniversalCameraData camera, UniversalResourceData resources, AgesShadowSettings settings,
                        AgesShadowLight sun, IReadOnlyList<AgesShadowLight> locals, TextureHandle output)
        {
            var handle = _world.Handle;
            var pipeline = _world.Pipeline;
            handle.Complete();
            LastProjected = false;
            LastDebugDrawn = false;
            LocalMask = TextureHandle.nullHandle;
            _localLights.Clear();

            _world.ApplyConfig(settings);
            if (pipeline is Gpu.IAgesVsmPagePipelineExtensions options)
                options.PrefilteredDistant = settings != null && settings.prefilteredDistant;
            if (pipeline != null && pipeline.TryGetFeedback(out var feedback))
            {
                AgesCore.Check(handle.Api.submit_feedback(handle.Context, &feedback), "submit_feedback");
                _world.Record(feedback);
            }

            var cam = camera.camera;
            int width = camera.cameraTargetDescriptor.width, height = camera.cameraTargetDescriptor.height;
            var view = _world.SyncView(cam, width, height);
            _pairCount = 0;
            if (sun != null) _pairs[_pairCount++] = new AgesVsmViewLight { view = view, light = _world.SyncLight(sun) };
            int firstLocal = _pairCount;
            for (int i = 0; i < locals.Count && i < AgesVsmLocalLight.MaxProjected; i++)
                _pairs[_pairCount++] = new AgesVsmViewLight { view = view, light = _world.SyncLight(locals[i]) };
            _world.SyncCasters();

            _frameNumber++;
#if UNITY_EDITOR
            UnityEditor.SessionState.SetInt("Ages.Shadows.Frame", (int)_frameNumber);
#endif
            _recent[_frameNumber % _recent.Length] = (_frameNumber, cam);
            var frame = new AgesVsmFrameDesc
            {
                size = (uint)sizeof(AgesVsmFrameDesc), version = AgesVsmH.AGES_VSM_FRAME_DESC_VERSION,
                frame_number = _frameNumber,
                flags = _world.CachingDisabled ? AgesVsmH.AGES_VSM_FRAME_CACHE_DISABLED : 0,
                pairs = (AgesVsmViewLight*)_pairs.GetUnsafePtr(), pair_count = (uint)_pairCount,
            };
            var info = new AgesVsmFrameInfo { size = (uint)sizeof(AgesVsmFrameInfo), version = AgesVsmH.AGES_VSM_FRAME_INFO_VERSION };
            AgesCore.Check(handle.Api.begin_frame(handle.Context, &frame, &info), "begin_frame");
            try
            {
                return Frame(rg, camera, resources, settings, sun, locals, firstLocal, output, info);
            }
            finally
            {
                Remember(cam, width, height, LastInfo);
                AgesCore.Check(handle.Api.end_frame(handle.Context), "end_frame");
            }
        }

        /// <summary>For a camera without any virtual shadow light: shaders stop reading the last camera's.</summary>
        public void ClearLocalLights(RenderGraph rg)
        {
            if (_world.Pipeline is Gpu.IAgesVsmPagePipelineExtensions extra)
                extra.RecordProjectionLocal(rg, _ctx, default, TextureHandle.nullHandle, TextureHandle.nullHandle, TextureHandle.nullHandle);
        }

        bool Frame(RenderGraph rg, UniversalCameraData camera, UniversalResourceData resources, AgesShadowSettings settings,
                   AgesShadowLight sun, IReadOnlyList<AgesShadowLight> locals, int firstLocal, TextureHandle output,
                   AgesVsmFrameInfo info)
        {
            var handle = _world.Handle;
            var pipeline = _world.Pipeline;

            var desc = new AgesVsmResourceDesc { size = (uint)sizeof(AgesVsmResourceDesc), version = AgesVsmH.AGES_VSM_RESOURCE_DESC_VERSION };
            AgesCore.Check(handle.Api.get_resource_desc(handle.Context, &desc), "get_resource_desc");
            if (desc.generation != _resourceGeneration || _swapCount != Vsm.SwapCount || (pipeline != null && !_resourcesOk))
            {
                _resourcesOk = pipeline != null && pipeline.EnsureResources(desc);
                _resourceGeneration = desc.generation;
                _swapCount = Vsm.SwapCount;
            }
            LastResources = desc;

            var pre = Invalidate(AgesVsmH.AGES_VSM_PHASE_PRE, ref _preItems);
            LastPreItems = pre.Length;
            var post = Invalidate(AgesVsmH.AGES_VSM_PHASE_POST, ref _postItems);
            LastPostItems = post.Length;

            // Light setup over the pairs: five at most, so it stays inline.
            SetupLights((int)info.pair_count);
            AgesCore.Check(handle.Api.commit_setup(handle.Context, &info), "commit_setup");
            LastInfo = info;
            ReadOutputs(info, out var upload);

            LastVsmId = -1;
            LastBindingFlags = 0;
            if (sun != null && FindBinding(info, 0, out var binding))
            {
                LastVsmId = binding.vsm_id;
                LastBindingFlags = binding.flags;
            }
            for (int pair = firstLocal; pair < _pairCount; pair++)
                if (FindBinding(info, pair, out var local))
                {
                    var light = locals[pair - firstLocal];
                    _local[_localLights.Count] = new AgesVsmLocalLight { VsmId = local.vsm_id, Position = light.transform.position };
                    _localLights.Add((light, local.vsm_id));
                }

            if (pipeline == null || !_resourcesOk)
            {
                _world.Registry.EndFrame();
                return false;
            }

            var registry = _world.Registry;
            _ctx.Camera = camera.camera;
            _ctx.CameraData = camera;
            _ctx.FrameNumber = _frameNumber;
            _ctx.RasterViews = _rasterViewCopy;
            _ctx.RasterViewCount = (int)info.raster_view_count;
            _ctx.ShadowMapSlots = (int)info.num_shadow_map_slots;
            _ctx.InstanceCount = registry.InstanceCount;
            _ctx.StaticSeparate = desc.pool_slices > 1;
            upload.Instances = registry.Prepare();
            upload.InstanceRecords = registry.Records;

            pipeline.BeginFrame(rg, _ctx, upload);
            pipeline.RecordInvalidation(rg, _ctx, AgesVsmH.AGES_VSM_PHASE_PRE, pre);
            registry.RecordUpload(rg, _ctx.Instances);
            pipeline.RecordInvalidation(rg, _ctx, AgesVsmH.AGES_VSM_PHASE_POST, post);

            var depth = resources.cameraDepthTexture;
            var normals = resources.cameraNormalsTexture;
            if (NormalFallback) normals = AgesScreenShadow.RecordCleanNormals(rg, camera, depth, normals);
            pipeline.RecordPageSetup(rg, _ctx, depth, normals);
            if ((info.flags & AgesVsmH.AGES_VSM_INFO_ANY_TO_RENDER) != 0)
                RecordRaster(rg, pipeline);
            pipeline.RecordPostRaster(rg, _ctx);

            if (DebugView.HasValue && LastVsmId >= 0 && pipeline is Gpu.IAgesVsmPagePipelineExtensions debug)
            {
                debug.RecordDebugView(rg, _ctx, LastVsmId, DebugView.Value, resources.cameraDepthTexture, DebugOutput);
                LastDebugDrawn = true;
            }

            if (pipeline is Gpu.IAgesVsmPagePipelineExtensions extra)
            {
                // Every frame: without lights this clears the count the shaders read.
                if (_localLights.Count > 0) LocalMask = CreateLocalMask(rg, camera);
                extra.RecordProjectionLocal(rg, _ctx, new ReadOnlySpan<AgesVsmLocalLight>(_local, 0, _localLights.Count),
                                            depth, normals, LocalMask);
            }

            if (LastVsmId < 0) return false;
            pipeline.RecordProjectionDirectional(rg, _ctx, LastVsmId, depth, normals, output);
            AgesScreenShadow.RecordStrength(rg, output, camera, sun.Light.shadowStrength);
            LastProjected = true;
            return true;
        }

        bool FindBinding(in AgesVsmFrameInfo info, int pair, out AgesVsmLightBinding binding)
        {
            for (int i = 0; i < info.light_binding_count; i++)
                if (_bindings[i].view.id == _pairs[pair].view.id && _bindings[i].light.id == _pairs[pair].light.id)
                {
                    binding = _bindings[i];
                    return true;
                }
            binding = default;
            return false;
        }

        static TextureHandle CreateLocalMask(RenderGraph rg, UniversalCameraData camera) =>
            rg.CreateTexture(new TextureDesc(camera.cameraTargetDescriptor.width, camera.cameraTargetDescriptor.height)
            {
                format = UnityEngine.Experimental.Rendering.GraphicsFormat.R8G8B8A8_UNorm,
                enableRandomWrite = true,
                name = "_AgesVsmLocalShadowMask",
                filterMode = FilterMode.Point,
            });

        // Clusters first: with HZB culling on, the other casters are culled against what they drew.
        void RecordRaster(RenderGraph rg, IAgesVsmPagePipeline pipeline)
        {
            var backends = _world.Backends;
            foreach (var b in backends)
                if (IsCluster(b)) b.RecordRaster(rg, _ctx);
            if (pipeline is Gpu.IAgesVsmPagePipelineExtensions hzb) hzb.RecordOccluderHzb(rg, _ctx); // no-op when off
            foreach (var b in backends)
                if (!IsCluster(b)) b.RecordRaster(rg, _ctx);
        }

        static bool IsCluster(IAgesVsmCasterBackend b) => b.GetType().Name.Contains("Cluster");

        // ---- native calls ----------------------------------------------------

        NativeArray<AgesVsmInvalidationItem> Invalidate(int phase, ref NativeArray<AgesVsmInvalidationItem> items)
        {
            var handle = _world.Handle;
            var info = new AgesVsmInvalidationInfo { size = (uint)sizeof(AgesVsmInvalidationInfo), version = AgesVsmH.AGES_VSM_INVALIDATION_INFO_VERSION };
            AgesCore.Check(handle.Api.invalidation_begin(handle.Context, phase, &info), "invalidation_begin");
            int events = (int)info.event_count, perEvent = (int)info.max_items_per_event;
            // Jobs spread the per-event work; invalidation_end gathers their results.
            if (events >= JobThreshold && perEvent > 0)
            {
                AgesCore.Reserve(ref _scratch, events * perEvent);
                _jobStatus[0] = 0;
                var job = new VsmInvalidationJob
                {
                    Phase = phase, Count = events, BatchSize = BatchSize, ItemsPerEvent = perEvent,
                    Scratch = _scratch, Status = _jobStatus,
                };
                job.Schedule((events + BatchSize - 1) / BatchSize, 1).Complete();
                AgesCore.Check(_jobStatus[0], "invalidation_range");
            }
            int capacity = events * perEvent + (int)info.end_item_bound;
            AgesCore.Reserve(ref items, capacity);
            var view = AgesCore.View(items);
            uint count;
            int r = handle.Api.invalidation_end(handle.Context, phase, view, &count);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                AgesCore.Reserve(ref items, (int)count);
                r = handle.Api.invalidation_end(handle.Context, phase, AgesCore.View(items), &count);
            }
            AgesCore.Check(r, "invalidation_end");
            return items.GetSubArray(0, (int)count);
        }

        void SetupLights(int pairs)
        {
            var handle = _world.Handle;
            if (pairs < JobThreshold)
            {
                AgesCore.Check(handle.Api.setup_lights_range(handle.Context, 0, (uint)pairs, 0), "setup_lights_range");
                return;
            }
            _jobStatus[0] = 0;
            new VsmSetupLightsJob { Count = pairs, BatchSize = BatchSize, Status = _jobStatus }
                .Schedule((pairs + BatchSize - 1) / BatchSize, 1).Complete();
            AgesCore.Check(_jobStatus[0], "setup_lights_range");
        }

        void ReadOutputs(in AgesVsmFrameInfo info, out AgesVsmFrameUpload upload)
        {
            var handle = _world.Handle;
            uint count;

            AgesCore.Reserve(ref _constants, AgesVsmConstants.FrameConstantWords);
            AgesCore.Check(handle.Api.get_frame_constants(handle.Context, (AgesVsmFrameConstants*)_constants.GetUnsafePtr()), "get_frame_constants");

            int records = (int)info.projection_record_count;
            AgesCore.Reserve(ref _projectionIds, records);
            AgesCore.Reserve(ref _projectionRecords, records * AgesVsmConstants.ProjectionRecordSize);
            var ids = AgesCore.View(_projectionIds);
            var recs = new AgesView
            {
                data = _projectionRecords.GetUnsafePtr(),
                count = (ulong)(_projectionRecords.Length / AgesVsmConstants.ProjectionRecordSize),
                stride = (uint)AgesVsmConstants.ProjectionRecordSize,
            };
            AgesCore.Check(handle.Api.get_projection_records(handle.Context, ids, recs, &count), "get_projection_records");
            records = (int)count;

            AgesCore.Reserve(ref _nextData, (int)info.next_data_count);
            uint nextCount;
            AgesCore.Check(handle.Api.get_next_data(handle.Context, AgesCore.View(_nextData), &nextCount), "get_next_data");

            AgesCore.Reserve(ref _dynamicBits, (int)info.dynamic_primitive_word_count);
            uint words;
            AgesCore.Check(handle.Api.get_dynamic_primitive_bits(handle.Context, AgesCore.View(_dynamicBits), &words), "get_dynamic_primitive_bits");

            AgesCore.Reserve(ref _rasterViews, (int)info.raster_view_count);
            uint views;
            AgesCore.Check(handle.Api.get_raster_views(handle.Context, AgesCore.View(_rasterViews), &views), "get_raster_views");
            if (_rasterViewCopy.Length < views) _rasterViewCopy = new AgesVsmRasterView[math.ceilpow2((int)views)];
            for (int i = 0; i < views; i++) _rasterViewCopy[i] = _rasterViews[i];

            AgesCore.Reserve(ref _bindings, (int)info.light_binding_count);
            uint bindings;
            AgesCore.Check(handle.Api.get_light_bindings(handle.Context, AgesCore.View(_bindings), &bindings), "get_light_bindings");

            upload = new AgesVsmFrameUpload
            {
                Constants = _constants.GetSubArray(0, AgesVsmConstants.FrameConstantWords),
                ProjectionIds = _projectionIds.GetSubArray(0, records),
                ProjectionRecords = _projectionRecords.GetSubArray(0, records * AgesVsmConstants.ProjectionRecordSize),
                NextData = _nextData.GetSubArray(0, (int)nextCount),
                DynamicPrimitiveBits = _dynamicBits.GetSubArray(0, (int)words),
                PrevGpuDataValid = (info.flags & AgesVsmH.AGES_VSM_INFO_PREV_GPU_DATA) != 0,
            };
        }
    }
}
