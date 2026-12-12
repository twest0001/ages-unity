// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// IAgesManyLightFrameSource backed by the native ages_manylight library: mirrors
// the AgesManyLightSource components into a library scene, calls build_frame per
// camera and uploads the three light buffers.
#if AGES_MANYLIGHT_NATIVE
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.ManyLight
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesManyLightNativeSource : IAgesManyLightFrameSource, IDisposable
    {
        sealed class View
        {
            public AgesManylightView handle;
            public int lastUsed;
            public NativeArray<AgesManylightGpuLight> lightData;
            public NativeArray<uint> prevData;
            public NativeArray<float> ratioData;
            public GraphicsBuffer lights, prevIndex, powerRatio;

            public void Reserve(int count)
            {
                if (lightData.IsCreated && lightData.Length >= count) return;
                Release();
                int n = Mathf.NextPowerOfTwo(Mathf.Max(count, 64));
                n = Mathf.Min(n, (int)AgesManylightH.AGES_MANYLIGHT_MAX_VIEW_LIGHTS);
                lightData = new NativeArray<AgesManylightGpuLight>(n, Allocator.Persistent);
                prevData = new NativeArray<uint>(n, Allocator.Persistent);
                ratioData = new NativeArray<float>(n, Allocator.Persistent);
                lights = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, AgesManyLightGpuLight.Size);
                prevIndex = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, 4);
                powerRatio = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, 4);
            }

            public void Release()
            {
                if (lightData.IsCreated) lightData.Dispose();
                if (prevData.IsCreated) prevData.Dispose();
                if (ratioData.IsCreated) ratioData.Dispose();
                lights?.Release();
                prevIndex?.Release();
                powerRatio?.Release();
                lights = prevIndex = powerRatio = null;
            }
        }

        readonly Dictionary<EntityId, View> _views = new Dictionary<EntityId, View>();
        readonly Dictionary<EntityId, AgesManylightLight> _lights = new Dictionary<EntityId, AgesManylightLight>();
        readonly HashSet<EntityId> _seen = new HashSet<EntityId>();
        readonly List<EntityId> _gone = new List<EntityId>();
        readonly List<AgesManylightLight> _updateHandles = new List<AgesManylightLight>();
        readonly List<AgesManylightLightDesc> _updateDescs = new List<AgesManylightLightDesc>();
        AgesManylightScene _scene;
        int _syncedFrame = -1;
        int _calls;

        /// <summary>Set by the renderer feature before TryBuildFrame.</summary>
        public AgesManyLightQuality Quality = new AgesManyLightQuality();

        static ref AgesManylightApi Api => ref ManyLightSystem.Handle.Api;
        static void* Ctx => ManyLightSystem.Handle.Context;

        [RuntimeInitializeOnLoadMethod]
#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        static void Register()
        {
            if (AgesManyLightFrames.Source != null) return;
            var source = new AgesManyLightNativeSource();
            AgesManyLightFrames.Source = source;
#if UNITY_EDITOR
            // The scene in the library outlives the managed domain: destroy it first.
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += source.Dispose;
#endif
        }

        public bool TryBuildFrame(Camera camera, int viewWidth, int viewHeight, out AgesManyLightFrame frame)
        {
            frame = default;
            if (!ManyLightSystem.TryOpen())
            {
                // No library: the feature falls back to its managed stand-in from the next frame.
                if (ReferenceEquals(AgesManyLightFrames.Source, this)) AgesManyLightFrames.Source = null;
                return false;
            }
            if (camera.orthographic || AgesManyLightSource.All.Count == 0 || !EnsureScene()) return false;
            Sync();

            var q = NativeQuality();
            AgesCore.Check(Api.set_quality(Ctx, _scene, &q), "set_quality");

            var view = ViewFor(camera);
            if (view == null) return false;
            view.Reserve(Mathf.Min(_lights.Count, (int)AgesManylightH.AGES_MANYLIGHT_MAX_VIEW_LIGHTS));

            var input = Input(camera, viewWidth, viewHeight);
            var output = new AgesManylightFrameOutput { size = (uint)sizeof(AgesManylightFrameOutput), version = 1 };
            AgesManylightGpuConstants constants;
            var lights = ViewOf(view.lightData);
            var prev = ViewOf(view.prevData);
            var ratio = ViewOf(view.ratioData);
            int result = Api.build_frame(Ctx, _scene, view.handle, &input, &output, &constants, &lights, &prev, &ratio);
            if (result < 0)
            {
                Debug.LogError($"[ages:manylight] build_frame failed ({result})");
                return false;
            }

            int count = (int)output.light_count;
            if (count > 0)
            {
                view.lights.SetData(view.lightData, 0, 0, count);
                view.prevIndex.SetData(view.prevData, 0, 0, count);
                view.powerRatio.SetData(view.ratioData, 0, 0, count);
            }
            // Same 416-byte layout; the shaders' block is the contract's.
            frame.constants = *(AgesManyLightGpuConstants*)&constants;
            frame.lights = view.lights;
            frame.prevIndex = view.prevIndex;
            frame.powerRatio = view.powerRatio;
            frame.resetHistory = output.history_valid == 0;
            return true;
        }

        static AgesView ViewOf<T>(NativeArray<T> array) where T : unmanaged => new AgesView
        {
            data = array.GetUnsafePtr(),
            count = (ulong)array.Length,
            stride = (uint)sizeof(T),
        };

        bool EnsureScene()
        {
            if (_scene.id != 0)
            {
                var info = new AgesManylightSceneInfo { size = (uint)sizeof(AgesManylightSceneInfo), version = 1 };
                if (Api.scene_info(Ctx, _scene, &info) >= 0) return true;
                Forget(); // the library was reloaded without its state
            }
            var desc = new AgesManylightSceneDesc { size = (uint)sizeof(AgesManylightSceneDesc), version = 1 };
            AgesManylightScene scene;
            int result = Api.scene_create(Ctx, &desc, &scene);
            if (result < 0) return false;
            _scene = scene;
            return true;
        }

        void Forget()
        {
            _scene = default;
            _lights.Clear();
            foreach (var view in _views.Values) view.Release();
            _views.Clear();
            _syncedFrame = -1;
        }

        // Once per frame: create, update and destroy native lights to match the components.
        void Sync()
        {
            if (Application.isPlaying && _syncedFrame == Time.frameCount) return;
            _syncedFrame = Time.frameCount;
            _seen.Clear();
            _updateHandles.Clear();
            _updateDescs.Clear();
            foreach (var source in AgesManyLightSource.All)
            {
                var id = source.GetEntityId();
                _seen.Add(id);
                var desc = Describe(source);
                if (_lights.TryGetValue(id, out var light))
                {
                    _updateHandles.Add(light);
                    _updateDescs.Add(desc);
                }
                else
                {
                    AgesManylightLight created;
                    if (Api.light_create(Ctx, _scene, &desc, &created) >= 0) _lights.Add(id, created);
                }
            }
            _gone.Clear();
            foreach (var pair in _lights)
                if (!_seen.Contains(pair.Key)) _gone.Add(pair.Key);
            foreach (var id in _gone)
            {
                Api.light_destroy(Ctx, _scene, _lights[id]);
                _lights.Remove(id);
            }
            if (_updateHandles.Count == 0) return;
            using var handles = new NativeArray<AgesManylightLight>(_updateHandles.Count, Allocator.Temp);
            using var descs = new NativeArray<AgesManylightLightDesc>(_updateDescs.Count, Allocator.Temp);
            var h = handles;
            var d = descs;
            for (int i = 0; i < _updateHandles.Count; i++)
            {
                h[i] = _updateHandles[i];
                d[i] = _updateDescs[i];
            }
            Api.lights_update(Ctx, _scene, (AgesManylightLight*)h.GetUnsafePtr(), (AgesManylightLightDesc*)d.GetUnsafePtr(),
                              (uint)h.Length);
        }

        static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        static AgesManylightLightDesc Describe(AgesManyLightSource s)
        {
            var t = s.transform;
            var color = s.color.linear;
            return new AgesManylightLightDesc
            {
                size = (uint)sizeof(AgesManylightLightDesc),
                version = 1,
                type = (int)s.type,
                flags = AgesManylightH.AGES_MANYLIGHT_LIGHT_ENABLED |
                        (s.castShadows ? AgesManylightH.AGES_MANYLIGHT_LIGHT_CAST_SHADOW : 0u),
                position = Vec(t.position),
                range = s.range,
                color = Vec(new Vector3(color.r, color.g, color.b)),
                intensity = s.intensity,
                direction = Vec(t.forward),
                tangent = Vec(t.right),
                spot_inner_angle_rad = s.innerAngle * Mathf.Deg2Rad,
                spot_outer_angle_rad = s.outerAngle * Mathf.Deg2Rad,
                source_radius = s.sourceRadius,
                source_length = s.sourceLength,
                rect_width = s.rectSize.x,
                rect_height = s.rectSize.y,
                diffuse_scale = 1f,
                specular_scale = 1f,
                layer_mask = 0xFFFFFFFFu,
            };
        }

        View ViewFor(Camera camera)
        {
            var id = camera.GetEntityId();
            if (!_views.TryGetValue(id, out var view))
            {
                if (_views.Count >= AgesManylightH.AGES_MANYLIGHT_MAX_VIEWS) DropOldestView();
                AgesManylightView handle;
                if (Api.view_create(Ctx, _scene, &handle) < 0) return null;
                _views.Add(id, view = new View { handle = handle });
            }
            view.lastUsed = ++_calls;
            return view;
        }

        void DropOldestView()
        {
            EntityId oldest = default;
            int best = int.MaxValue;
            foreach (var pair in _views)
            {
                if (pair.Value.lastUsed >= best) continue;
                best = pair.Value.lastUsed;
                oldest = pair.Key;
            }
            if (best != int.MaxValue) Release(oldest);
        }

        AgesManylightQuality NativeQuality()
        {
            var s = Quality;
            var q = new AgesManylightQuality { size = (uint)sizeof(AgesManylightQuality), version = 1 };
            AgesCore.Check(Api.quality_preset(Ctx, AgesManylightH.AGES_MANYLIGHT_PRESET_DEFAULT, &q), "quality_preset");
            uint features = 0;
            if (s.guideByHistory) features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_GUIDE_BY_HISTORY;
            if (s.temporal) features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_TEMPORAL;
            if (s.spatial) features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_SPATIAL;
            if (s.screenTraces) features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_SCREEN_TRACES;
            if (s.hardwareRays && SystemInfo.supportsInlineRayTracing)
                features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_HARDWARE_RAYS;
            if (s.softShadows) features |= AgesManylightH.AGES_MANYLIGHT_FEATURE_SOFT_SHADOWS;
            q.features = features;
            q.downsample_mode = (uint)s.resolution;
            q.samples_per_pixel = (uint)Mathf.Max(s.samplesPerPixel, 1);
            q.max_lights_per_cell = (uint)s.maxLightsPerCell;
            q.grid_pixel_size = (uint)s.gridPixelSize;
            q.grid_slices = (uint)s.gridSlices;
            q.grid_max_distance_m = s.gridMaxDistance;
            q.min_sample_weight = s.minSampleWeight;
            q.max_shading_weight = s.maxShadingWeight;
            q.max_shading_weight_hidden = s.maxShadingWeightHidden;
            q.hidden_pdf_weight = s.hiddenWeight;
            q.hidden_pdf_weight_history_miss = s.hiddenWeightHistoryMiss;
            q.screen_trace_max_iterations = (uint)s.traceIterations;
            q.screen_trace_max_distance_m = s.traceMaxDistance;
            q.screen_trace_depth_thickness = s.traceDepthThickness;
            q.screen_trace_depth_thickness_no_fallback = s.traceDepthThicknessNoRays;
            q.screen_trace_normal_bias_m = s.traceNormalBias;
            q.temporal_min_frames_history_miss = (uint)s.minFramesOnHistoryMiss;
            q.temporal_max_frames = (uint)(s.temporal ? s.maxFramesAccumulated : 1);
            q.neighborhood_clamp_scale = s.neighborhoodClampScale;
            q.history_distance_threshold = s.historyDistanceThreshold;
            q.spatial_depth_weight_scale = s.spatialDepthWeightScale;
            q.spatial_kernel_radius = s.spatialKernelRadius;
            q.spatial_num_samples = (uint)s.spatialSamples;
            q.spatial_max_disocclusion_frames = (uint)s.spatialMaxDisocclusionFrames;
            q.spatial_disocclusion_diffuse_scale = s.disocclusionDiffuseScale;
            q.spatial_disocclusion_specular_scale = s.disocclusionSpecularScale;
            q.spatial_history_stddev_threshold = s.historyStdDevThreshold;
            return q;
        }

        static AgesManylightFrameInput Input(Camera camera, int width, int height)
        {
            var t = camera.transform;
            var position = t.position;
            var viewMatrix = camera.worldToCameraMatrix;
            viewMatrix.SetColumn(3, new Vector4(0f, 0f, 0f, 1f)); // camera-relative input
            var projection = camera.nonJitteredProjectionMatrix;
            var viewProj = GL.GetGPUProjectionMatrix(projection, true) * viewMatrix;

            var api = SystemInfo.graphicsDeviceType;
            uint flags = 0;
            if (api != GraphicsDeviceType.OpenGLCore && api != GraphicsDeviceType.OpenGLES3)
                flags |= AgesManylightH.AGES_MANYLIGHT_CLIP_DEPTH_ZERO_TO_ONE;
            if (SystemInfo.usesReversedZBuffer) flags |= AgesManylightH.AGES_MANYLIGHT_CLIP_REVERSED_Z;
            if (SystemInfo.graphicsUVStartsAtTop) flags |= AgesManylightH.AGES_MANYLIGHT_CLIP_UV_Y_DOWN;

            var input = new AgesManylightFrameInput
            {
                size = (uint)sizeof(AgesManylightFrameInput),
                version = 1,
                camera_forward = Vec(t.forward),
                near_plane = camera.nearClipPlane,
                camera_right = Vec(t.right),
                // |m02| / |m12| widen the bound for off-centre projections.
                tan_half_fov_x = (1f + Mathf.Abs(projection.m02)) / Mathf.Abs(projection.m00),
                camera_up = Vec(t.up),
                tan_half_fov_y = (1f + Mathf.Abs(projection.m12)) / Mathf.Abs(projection.m11),
                view_width = (uint)width,
                view_height = (uint)height,
                flags = flags,
                pre_exposure = 1f,
                delta_time = Time.deltaTime,
                far_plane = camera.farClipPlane,
            };
            input.camera_position[0] = position.x;
            input.camera_position[1] = position.y;
            input.camera_position[2] = position.z;
            for (int i = 0; i < 16; i++) input.world_cr_to_clip[i] = viewProj[i]; // column-major
            return input;
        }

        public void ReleaseCamera(Camera camera) => Release(camera.GetEntityId());

        void Release(EntityId id)
        {
            if (!_views.TryGetValue(id, out var view)) return;
            if (_scene.id != 0 && ManyLightSystem.Handle.IsAttached) Api.view_destroy(Ctx, _scene, view.handle);
            view.Release();
            _views.Remove(id);
        }

        public void Dispose()
        {
            if (_scene.id != 0 && ManyLightSystem.Handle.IsAttached) Api.scene_destroy(Ctx, _scene);
            Forget();
        }
    }
}
#endif
