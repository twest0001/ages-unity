// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One camera's ages_gi view: plans the frame, copies the records into GPU buffers
// and draws the requested card captures.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Gi
{
    /// <summary>What a camera's view holds, for the debugger window.</summary>
    public struct AgesGiViewInfo
    {
        public Camera Camera;
        public AgesGiSettings Settings;
        public AgesGiFrameCounts Counts;
        public AgesGiViewStats Stats;
        public Texture Albedo, Normal, Emissive, Depth;
    }

    internal sealed unsafe class AgesGiViewState : IDisposable
    {
        readonly AgesGIWorld _world;
        readonly Camera _camera;
        readonly AgesGiSceneData _data = new AgesGiSceneData();

        AgesGiView _view;
        bool _created;
        int _qualityVersion;
        AgesGiSettings _settings;
        AgesGiFrameCounts _counts;

        RenderTexture _albedo, _normal, _emissive, _depth, _depthBuffer;
        GraphicsBuffer _cards, _clipmaps, _indirection, _probes, _traces;
        NativeArray<AgesGiGpuCard> _cardData;
        NativeArray<AgesGiCaptureRequest> _captureData;
        NativeArray<uint> _directData, _indirectData, _indirectionData, _traceData;
        NativeArray<AgesGiGpuClipmap> _clipmapData;
        NativeArray<AgesGiGpuProbe> _probeData;

        Vector3[] _probePoints = Array.Empty<Vector3>();
        Vector3 _lastPosition;
        Quaternion _lastRotation;
        int _lastFrame = -1;
        bool _capturePending;
        int _captureCount;
        uint _extraFlags;
        uint _updates;
        readonly Action<CommandBuffer> _recordCapture;
        MaterialPropertyBlock _properties;

        public AgesGiViewState(AgesGIWorld world, Camera camera)
        {
            _world = world;
            _camera = camera;
            _recordCapture = RecordCapture;
        }

        public Camera Camera => _camera;
        public void SetProbePoints(Vector3[] points) => _probePoints = points;
        public void AddFrameFlags(uint flags) => _extraFlags |= flags;

        public bool TryUpdate(out AgesGiSceneData data)
        {
            data = _data;
            // A camera rendered twice in one played frame keeps its plan. Outside Play
            // mode the frame count may stand still between repaints: always replan.
            int frame = Time.renderedFrameCount;
            if (_created && Application.isPlaying && frame == _lastFrame) return true;

            var api = GiSystem.Handle.Api;
            void* ctx = GiSystem.Handle.Context;
            if (!Prepare()) return false;

            Transform t = _camera.transform;
            Vector3 position = t.position;
            uint flags = _extraFlags;
            _extraFlags = 0;
            if (_lastFrame < 0 || (position - _lastPosition).sqrMagnitude > 25 || Quaternion.Angle(t.rotation, _lastRotation) > 60)
                flags |= AgesGiH.AGES_GI_FRAME_CAMERA_CUT;
            // The renderer never ran last frame's captures: ask for everything again.
            if (_capturePending) flags |= AgesGiH.AGES_GI_FRAME_RECAPTURE_ALL;
            _capturePending = false;
            _lastPosition = position;
            _lastRotation = t.rotation;
            _lastFrame = frame;

            var input = new AgesGiFrameInput
            {
                size = (uint)sizeof(AgesGiFrameInput),
                version = AgesGiH.AGES_GI_FRAME_VERSION,
                frame_index = _updates++,
                flags = flags,
            };
            input.camera_position[0] = position.x;
            input.camera_position[1] = position.y;
            input.camera_position[2] = position.z;

            var counts = new AgesGiFrameCounts
            {
                size = (uint)sizeof(AgesGiFrameCounts),
                version = AgesGiH.AGES_GI_FRAME_VERSION,
            };
            fixed (Vector3* points = _probePoints)
            {
                var view = new AgesCview { data = points, count = (ulong)_probePoints.Length, stride = (uint)sizeof(Vector3) };
                AgesCore.Check(api.view_update(ctx, _view, &input, _probePoints.Length > 0 ? &view : null, &counts), "view_update");
            }
            _counts = counts;
            Write(position);
            return true;
        }

        bool Prepare()
        {
            var api = GiSystem.Handle.Api;
            void* ctx = GiSystem.Handle.Context;
            var quality = _world.Quality;
            int version = quality != null ? quality.Version * 397 ^ quality.GetHashCode() : 0;
            if (_created && version == _qualityVersion) return true;

            if (!GiSystem.TryDefaultSettings(out var wanted)) return false;
            if (quality != null) quality.Apply(ref wanted);
            if (!_created)
            {
                AgesGiView view;
                AgesCore.Check(api.view_create(ctx, _world.Scene, &wanted, &view), "view_create");
                _view = view;
                _created = true;
            }
            else AgesCore.Check(api.view_set_settings(ctx, _view, &wanted), "view_set_settings");
            _qualityVersion = version;

            var actual = new AgesGiSettings { size = (uint)sizeof(AgesGiSettings), version = AgesGiH.AGES_GI_SETTINGS_VERSION };
            AgesCore.Check(api.view_get_settings(ctx, _view, &actual), "view_get_settings");
            _settings = actual;
            CreateTextures((int)actual.atlas_width, (int)actual.atlas_height);
            return true;
        }

        void CreateTextures(int width, int height)
        {
            if (_albedo != null && _albedo.width == width && _albedo.height == height) return;
            ReleaseTextures();
            _albedo = Atlas("AGES GI Card Albedo", width, height, GraphicsFormat.R8G8B8A8_SRGB);
            _normal = Atlas("AGES GI Card Normal", width, height, GraphicsFormat.A2B10G10R10_UNormPack32);
            _emissive = Atlas("AGES GI Card Emissive", width, height, GraphicsFormat.B10G11R11_UFloatPack32);
            _depth = Atlas("AGES GI Card Depth", width, height, GraphicsFormat.R16_UNorm);
            _depthBuffer = new RenderTexture(width, height, GraphicsFormat.None, GraphicsFormat.D32_SFloat)
            {
                name = "AGES GI Card Z", hideFlags = HideFlags.HideAndDontSave,
            };
            _depthBuffer.Create();
        }

        static RenderTexture Atlas(string name, int width, int height, GraphicsFormat format)
        {
            var texture = new RenderTexture(width, height, format, GraphicsFormat.None)
            {
                name = name, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            texture.Create();
            return texture;
        }

        static void Fit<T>(ref NativeArray<T> array, uint count) where T : unmanaged
        {
            int needed = Mathf.Max((int)count, 1);
            if (array.IsCreated && array.Length >= needed) return;
            if (array.IsCreated) array.Dispose();
            array = new NativeArray<T>(Mathf.NextPowerOfTwo(needed), Allocator.Persistent);
        }

        static AgesView View<T>(NativeArray<T> array) where T : unmanaged =>
            new AgesView { data = array.GetUnsafePtr(), count = (ulong)array.Length, stride = (uint)sizeof(T) };

        static void Upload<T>(ref GraphicsBuffer buffer, NativeArray<T> data, uint count) where T : unmanaged
        {
            if (buffer == null || buffer.count < data.Length)
            {
                buffer?.Release();
                buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, data.Length, sizeof(T));
            }
            if (count > 0) buffer.SetData(data, 0, 0, (int)count);
        }

        void Write(Vector3 position)
        {
            Fit(ref _cardData, _counts.card_count);
            Fit(ref _captureData, _counts.capture_count);
            Fit(ref _directData, _counts.direct_count);
            Fit(ref _indirectData, _counts.indirect_count);
            Fit(ref _clipmapData, _counts.clipmap_count);
            Fit(ref _indirectionData, _counts.indirection_count);
            Fit(ref _probeData, _counts.probe_count);
            Fit(ref _traceData, _counts.probe_trace_count);

            var buffers = new AgesGiFrameBuffers
            {
                size = (uint)sizeof(AgesGiFrameBuffers),
                version = AgesGiH.AGES_GI_FRAME_VERSION,
                cards = View(_cardData),
                captures = View(_captureData),
                direct = View(_directData),
                indirect = View(_indirectData),
                clipmaps = View(_clipmapData),
                indirection = View(_indirectionData),
                probes = View(_probeData),
                probe_traces = View(_traceData),
            };
            AgesCore.Check(GiSystem.Handle.Api.view_write(GiSystem.Handle.Context, _view, &buffers), "view_write");

            Upload(ref _cards, _cardData, _counts.card_count);
            Upload(ref _clipmaps, _clipmapData, _counts.clipmap_count);
            Upload(ref _indirection, _indirectionData, _counts.indirection_count);
            Upload(ref _probes, _probeData, _counts.probe_count);
            Upload(ref _traces, _traceData, _counts.probe_trace_count);

            _data.CameraPosition = position;
            _data.ResetFlags = _counts.reset_flags;
            _data.Cards = _cards;
            _data.CardCount = (int)_counts.card_count;
            _data.Clipmaps = _clipmaps;
            _data.ClipmapCount = (int)_counts.clipmap_count;
            _data.Indirection = _indirection;
            _data.Probes = _probes;
            _data.MaxProbes = (int)_settings.max_probes;
            _data.ProbeTraces = _traces;
            _data.ProbeTraceCount = (int)_counts.probe_trace_count;
            _data.ProbeResolution = (int)_settings.probe_resolution;
            _data.CardAlbedo = _albedo;
            _data.CardNormal = _normal;
            _data.CardEmissive = _emissive;
            _data.CardDepth = _depth;
            _data.AtlasWidth = (int)_settings.atlas_width;
            _data.AtlasHeight = (int)_settings.atlas_height;

            _data.ResetTiles.Clear();
            _data.DirectTiles.Clear();
            _data.IndirectTiles.Clear();
            for (int i = 0; i < _counts.capture_count; i++)
            {
                var capture = _captureData[i];
                if ((capture.flags & AgesGiH.AGES_GI_CAPTURE_NEW) != 0)
                    AgesGi.AddCardTiles(_data.ResetTiles, capture.card_index, _cardData[(int)capture.card_index].atlas_size);
            }
            for (int i = 0; i < _counts.direct_count; i++)
                AgesGi.AddCardTiles(_data.DirectTiles, _directData[i], _cardData[(int)_directData[i]].atlas_size);
            for (int i = 0; i < _counts.indirect_count; i++)
                AgesGi.AddCardTiles(_data.IndirectTiles, _indirectData[i], _cardData[(int)_indirectData[i]].atlas_size);

            _captureCount = (int)_counts.capture_count;
            _capturePending = _captureCount > 0;
            _data.RecordCapture = _captureCount > 0 ? _recordCapture : null;

            _data.DistanceFieldCount = 0;
            _world.RequestDistanceFields(_camera, _data);
        }

        void RecordCapture(CommandBuffer cmd)
        {
            _capturePending = false;
            Material material = _world.CaptureMaterial;
            if (material == null) return;
            _properties ??= new MaterialPropertyBlock();

            var targets = new RenderTargetIdentifier[] { _albedo, _normal, _emissive, _depth };
            cmd.SetRenderTarget(targets, _depthBuffer);
            Matrix4x4 toRelative = Matrix4x4.Translate(-_data.CameraPosition);

            for (int i = 0; i < _captureCount; i++)
            {
                var capture = _captureData[i];
                var card = _cardData[(int)capture.card_index];
                cmd.SetViewport(new Rect(card.atlas_xy & 0xFFFFu, card.atlas_xy >> 16,
                                         card.atlas_size & 0xFFFFu, card.atlas_size >> 16));
                cmd.DrawProcedural(Matrix4x4.identity, material, 0, MeshTopology.Triangles, 3);

                if (!_world.TryGetObject(capture.instance.id, out var obj) || obj == null) continue;
                Mesh mesh = obj.Mesh;
                if (mesh == null) continue;
                Matrix4x4 matrix = toRelative * obj.transform.localToWorldMatrix;
                var materials = obj.Renderer.sharedMaterials;
                for (int s = 0; s < mesh.subMeshCount; s++)
                {
                    if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                    Surface(materials.Length > 0 ? materials[Mathf.Min(s, materials.Length - 1)] : null, card, obj.twoSided);
                    cmd.DrawMesh(mesh, matrix, material, s, 1, _properties);
                }
            }
        }

        static readonly int s_Center = Shader.PropertyToID("_AgesGiCapCenter");
        static readonly int s_AxisX = Shader.PropertyToID("_AgesGiCapAxisX");
        static readonly int s_AxisY = Shader.PropertyToID("_AgesGiCapAxisY");
        static readonly int s_AxisZ = Shader.PropertyToID("_AgesGiCapAxisZ");
        static readonly int s_Albedo = Shader.PropertyToID("_AgesGiCapAlbedo");
        static readonly int s_Emission = Shader.PropertyToID("_AgesGiCapEmission");
        static readonly int s_BaseMap = Shader.PropertyToID("_AgesGiCapBaseMap");
        static readonly int s_BaseMapSt = Shader.PropertyToID("_AgesGiCapBaseMap_ST");
        static readonly int s_EmissionMap = Shader.PropertyToID("_AgesGiCapEmissionMap");
        static readonly int s_TwoSided = Shader.PropertyToID("_AgesGiCapTwoSided");

        static Vector4 V(AgesVec3 v) => new Vector4(v.x, v.y, v.z, 0);

        // Reads the common URP and legacy material properties; other shaders capture white.
        void Surface(Material m, in AgesGiGpuCard card, bool twoSided)
        {
            Color albedo = Color.white, emission = Color.black;
            Texture baseMap = null, emissionMap = null;
            var st = new Vector4(1, 1, 0, 0);
            if (m != null)
            {
                string color = m.HasProperty("_BaseColor") ? "_BaseColor" : m.HasProperty("_Color") ? "_Color" : null;
                if (color != null) albedo = m.GetColor(color).linear;
                string map = m.HasProperty("_BaseMap") ? "_BaseMap" : m.HasProperty("_MainTex") ? "_MainTex" : null;
                if (map != null)
                {
                    baseMap = m.GetTexture(map);
                    Vector2 scale = m.GetTextureScale(map), offset = m.GetTextureOffset(map);
                    st = new Vector4(scale.x, scale.y, offset.x, offset.y);
                }
                if (m.IsKeywordEnabled("_EMISSION") && m.HasProperty("_EmissionColor"))
                {
                    emission = m.GetColor("_EmissionColor").linear;
                    if (m.HasProperty("_EmissionMap")) emissionMap = m.GetTexture("_EmissionMap");
                }
            }
            _properties.SetVector(s_Center, V(card.center));
            _properties.SetVector(s_AxisX, V(card.axis_x));
            _properties.SetVector(s_AxisY, V(card.axis_y));
            _properties.SetVector(s_AxisZ, V(card.axis_z));
            _properties.SetVector(s_Albedo, albedo);
            _properties.SetVector(s_Emission, emission);
            _properties.SetTexture(s_BaseMap, baseMap != null ? baseMap : Texture2D.whiteTexture);
            _properties.SetVector(s_BaseMapSt, st);
            _properties.SetTexture(s_EmissionMap, emissionMap != null ? emissionMap : Texture2D.whiteTexture);
            _properties.SetFloat(s_TwoSided, twoSided || (card.flags & AgesGiH.AGES_GI_CARD_TWO_SIDED) != 0 ? 1 : 0);
        }

        public bool TryGetInfo(out AgesGiViewInfo info)
        {
            info = default;
            if (!_created) return false;
            var stats = new AgesGiViewStats { size = (uint)sizeof(AgesGiViewStats), version = AgesGiH.AGES_GI_FRAME_VERSION };
            AgesCore.Check(GiSystem.Handle.Api.view_stats(GiSystem.Handle.Context, _view, &stats), "view_stats");
            info = new AgesGiViewInfo
            {
                Camera = _camera, Settings = _settings, Counts = _counts, Stats = stats,
                Albedo = _albedo, Normal = _normal, Emissive = _emissive, Depth = _depth,
            };
            return true;
        }

        void ReleaseTextures()
        {
            foreach (var texture in new[] { _albedo, _normal, _emissive, _depth, _depthBuffer })
                if (texture != null)
                {
                    texture.Release();
                    CoreUtils.Destroy(texture);
                }
            _albedo = _normal = _emissive = _depth = _depthBuffer = null;
        }

        /// <param name="destroyView">False once the library or the scene is gone.</param>
        public void Release(bool destroyView)
        {
            if (_created && destroyView && GiSystem.Handle.IsAttached)
                AgesCore.Check(GiSystem.Handle.Api.view_destroy(GiSystem.Handle.Context, _view), "view_destroy");
            _created = false;
            ReleaseTextures();
            _cards?.Release(); _clipmaps?.Release(); _indirection?.Release(); _probes?.Release(); _traces?.Release();
            _cards = _clipmaps = _indirection = _probes = _traces = null;
            if (_cardData.IsCreated) _cardData.Dispose();
            if (_captureData.IsCreated) _captureData.Dispose();
            if (_directData.IsCreated) _directData.Dispose();
            if (_indirectData.IsCreated) _indirectData.Dispose();
            if (_indirectionData.IsCreated) _indirectionData.Dispose();
            if (_traceData.IsCreated) _traceData.Dispose();
            if (_clipmapData.IsCreated) _clipmapData.Dispose();
            if (_probeData.IsCreated) _probeData.Dispose();
        }

        public void Dispose() => Release(true);
    }
}
