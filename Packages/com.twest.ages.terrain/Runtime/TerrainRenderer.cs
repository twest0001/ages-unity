// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// GPU side of one terrain: grid meshes per level of detail, height/weight/hole
// atlases, and per-camera level selection, draw lists and indirect draws.
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Terrain
{
    [BurstCompile]
    unsafe struct TerrainLodJob : IJobParallelFor
    {
        // Only the function pointer: job structs cannot hold the API table.
        [NativeDisableUnsafePtrRestriction] public IntPtr lodRange;
        [NativeDisableUnsafePtrRestriction] public void* ctx;
        public AgesTerrainInst inst;
        public AgesTerrainViewParams view;
        [NativeDisableParallelForRestriction] public NativeArray<float> sectionLod;

        public void Execute(int component)
        {
            var p = view;
            ((delegate* unmanaged[Cdecl]<void*, AgesTerrainInst, AgesTerrainViewParams*, uint, uint, float*, int>)lodRange)(ctx, inst, &p, (uint)component, (uint)component + 1u, (float*)sectionLod.GetUnsafePtr());
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed unsafe class TerrainRenderer : IDisposable
    {
        sealed class CameraData : IDisposable
        {
            public NativeArray<float> lod;
            public NativeArray<AgesTerrainDrawInstance> instances;
            public GraphicsBuffer lodBuffer, instanceBuffer, args;
            public readonly MaterialPropertyBlock[] blocks = new MaterialPropertyBlock[MaxLods];

            public void Dispose()
            {
                if (lod.IsCreated) lod.Dispose();
                if (instances.IsCreated) instances.Dispose();
                lodBuffer?.Dispose();
                instanceBuffer?.Dispose();
                args?.Dispose();
            }
        }

        const int MaxLods = 8;
        static readonly int k_Height = Shader.PropertyToID("_AgesHeight");
        static readonly int k_Weights = Shader.PropertyToID("_AgesWeights");
        static readonly int k_Visibility = Shader.PropertyToID("_AgesVisibility");
        static readonly int k_Instances = Shader.PropertyToID("_AgesInstances");
        static readonly int k_SectionLod = Shader.PropertyToID("_AgesSectionLod");

        readonly AgesTerrainComponent _owner;
        readonly Material _material;
        readonly Dictionary<Camera, CameraData> _cameras = new Dictionary<Camera, CameraData>();
        readonly Dictionary<Camera, AgesTerrainView> _views = new Dictionary<Camera, AgesTerrainView>();
        readonly Plane[] _planes = new Plane[6];
        readonly GraphicsBuffer[] _indices = new GraphicsBuffer[MaxLods];
        AgesTerrainInfo _info;
        Texture2D _height, _visibility;
        Texture2DArray _weights;

        public TerrainRenderer(AgesTerrainComponent owner, Shader shader)
        {
            _owner = owner;
            if (shader != null) _material = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
            BindFallbackBuffers();
        }

        public void RebuildAll()
        {
            _info = _owner.Info;
            ReleaseTextures();
            ReleaseCameras(false); // views stay: the library keeps them across a swap
            int lods = (int)_info.lod_count;
            int width = (int)_info.atlas_x, height = (int)_info.atlas_y;
            for (int l = 0; l < lods; l++) BuildIndices(l);
            _height = NewAtlas(width, height, TextureFormat.RGBA32, lods);
            _visibility = NewAtlas(width, height, TextureFormat.R8, lods);
            int groups = Mathf.Max(1, ((int)_info.layer_count + 3) / 4);
            _weights = new Texture2DArray(width, height, groups, TextureFormat.RGBA32, lods, true)
            {
                hideFlags = HideFlags.HideAndDontSave,
                wrapMode = TextureWrapMode.Clamp,
                filterMode = FilterMode.Bilinear,
            };
            Write(0, 0, _info.layout.components_x, _info.layout.components_y,
                  AgesTerrainH.AGES_TERRAIN_DIRTY_HEIGHTS | AgesTerrainH.AGES_TERRAIN_DIRTY_WEIGHTS | AgesTerrainH.AGES_TERRAIN_DIRTY_VISIBILITY);
        }

        public void Rebuild(in AgesTerrainDirty d) =>
            Write(d.component_x0, d.component_y0, d.component_x1, d.component_y1, d.flags);

        static Texture2D NewAtlas(int width, int height, TextureFormat format, int mips) =>
            new Texture2D(width, height, format, mips, true)
            {
                hideFlags = HideFlags.HideAndDontSave,
                wrapMode = TextureWrapMode.Clamp,
                filterMode = FilterMode.Point,
            };

        // Rewrite the texels of a component rectangle at every mip and upload.
        void Write(uint x0, uint y0, uint x1, uint y1, uint flags)
        {
            if (_height == null || x1 <= x0 || y1 <= y0) return;
            var h = TerrainSystem.Handle;
            h.Complete();
            var inst = _owner.Instance;
            for (uint mip = 0; mip < _info.lod_count; mip++)
            {
                if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_HEIGHTS) != 0)
                    Texels(inst, AgesTerrainH.AGES_TERRAIN_TEXELS_HEIGHT_NORMAL, mip, 0,
                           _height.GetPixelData<Color32>((int)mip), x0, y0, x1, y1);
                if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_VISIBILITY) != 0)
                    Texels(inst, AgesTerrainH.AGES_TERRAIN_TEXELS_VISIBILITY, mip, 0,
                           _visibility.GetPixelData<byte>((int)mip), x0, y0, x1, y1);
                if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_WEIGHTS) != 0)
                    for (uint group = 0; group * 4 < _info.layer_count; group++)
                        Texels(inst, AgesTerrainH.AGES_TERRAIN_TEXELS_WEIGHTS, mip, group,
                               _weights.GetPixelData<Color32>((int)mip, (int)group), x0, y0, x1, y1);
            }
            if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_HEIGHTS) != 0) _height.Apply(false, false);
            if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_VISIBILITY) != 0) _visibility.Apply(false, false);
            if ((flags & AgesTerrainH.AGES_TERRAIN_DIRTY_WEIGHTS) != 0) _weights.Apply(false, false);
        }

        void Texels<T>(AgesTerrainInst inst, int kind, uint mip, uint group, NativeArray<T> data,
                       uint x0, uint y0, uint x1, uint y1) where T : unmanaged
        {
            var h = TerrainSystem.Handle;
            var view = AgesCore.View(data);
            uint across = _info.layout.components_x;
            for (uint y = y0; y < y1; y++)
                AgesCore.Check(h.Api.texels_range(h.Context, inst, kind, mip, group, y * across + x0, y * across + x1, &view), "texels_range");
        }

        void BuildIndices(int lod)
        {
            int side = (int)(_info.layout.subsection_verts >> lod);
            var data = new uint[(side - 1) * (side - 1) * 6];
            int n = 0;
            for (int y = 0; y < side - 1; y++)
                for (int x = 0; x < side - 1; x++)
                {
                    uint i00 = (uint)(y * side + x), i10 = i00 + 1, i01 = i00 + (uint)side, i11 = i01 + 1;
                    data[n++] = i00; data[n++] = i11; data[n++] = i10;
                    data[n++] = i00; data[n++] = i01; data[n++] = i11;
                }
            _indices[lod] = new GraphicsBuffer(GraphicsBuffer.Target.Index, data.Length, sizeof(uint));
            _indices[lod].SetData(data);
        }

        CameraData DataFor(Camera cam)
        {
            if (_cameras.TryGetValue(cam, out var d)) return d;
            int components = (int)(_info.layout.components_x * _info.layout.components_y);
            int total = components * (int)(_info.layout.subsections * _info.layout.subsections);
            d = new CameraData
            {
                lod = new NativeArray<float>(components, Allocator.Persistent),
                instances = new NativeArray<AgesTerrainDrawInstance>(total, Allocator.Persistent),
                lodBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, components, sizeof(float)),
                instanceBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, total, sizeof(AgesTerrainDrawInstance)),
                args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments, MaxLods, GraphicsBuffer.IndirectDrawIndexedArgs.size),
            };
            for (int i = 0; i < MaxLods; i++) d.blocks[i] = new MaterialPropertyBlock();
            _cameras.Add(cam, d);
            return d;
        }

        bool EnsureView(Camera cam)
        {
            if (_views.ContainsKey(cam)) return true;
            if (_views.Count >= AgesTerrainH.AGES_TERRAIN_MAX_VIEWS) return false;
            var h = TerrainSystem.Handle;
            h.Complete();
            var desc = new AgesTerrainViewDesc { size = (uint)sizeof(AgesTerrainViewDesc), version = AgesTerrainH.AGES_TERRAIN_VIEW_DESC_VERSION };
            AgesTerrainView view;
            if (h.Api.view_create(h.Context, _owner.Instance, &desc, &view) < 0) return false;
            _views.Add(cam, view);
            return true;
        }

        public void Draw(Camera cam)
        {
            if (_material == null || _height == null || !EnsureView(cam)) return;
            var h = TerrainSystem.Handle;
            var d = DataFor(cam);
            var projection = cam.projectionMatrix;
            var p = new AgesTerrainViewParams
            {
                size = (uint)sizeof(AgesTerrainViewParams),
                version = AgesTerrainH.AGES_TERRAIN_VIEW_PARAMS_VERSION,
                position = AgesTerrainComponent.ToNative(cam.transform.position),
                screen_multiple = 0.5f * Mathf.Max(Mathf.Abs(projection.m00), Mathf.Abs(projection.m11)),
                lod_distance_scale = Mathf.Max(0.001f, _owner.lodDistanceScale),
            };
            // Components outside the camera still cast shadows into it.
            if (!_owner.castShadows)
            {
                GeometryUtility.CalculateFrustumPlanes(cam, _planes);
                p.frustum_plane_count = 6;
                for (int i = 0; i < 6; i++)
                {
                    var n = _planes[i].normal;
                    p.frustum_planes[i * 4] = n.x;
                    p.frustum_planes[i * 4 + 1] = n.y;
                    p.frustum_planes[i * 4 + 2] = n.z;
                    p.frustum_planes[i * 4 + 3] = _planes[i].distance;
                }
            }

            new TerrainLodJob { lodRange = (IntPtr)h.Api.lod_range, ctx = h.Context, inst = _owner.Instance, view = p, sectionLod = d.lod }
                .Schedule(d.lod.Length, 32).Complete();
            var list = new AgesTerrainDrawList { size = (uint)sizeof(AgesTerrainDrawList), version = AgesTerrainH.AGES_TERRAIN_DRAW_LIST_VERSION };
            var instances = AgesCore.View(d.instances);
            AgesCore.Check(h.Api.build_draw_list(h.Context, _owner.Instance, &p, (float*)d.lod.GetUnsafePtr(), &instances, &list),
                           "build_draw_list");
            if (list.total == 0) return;
            d.lodBuffer.SetData(d.lod);
            d.instanceBuffer.SetData(d.instances, 0, 0, (int)list.total);

            var origin = _owner.transform.position;
            var size = new Vector3((_info.grid_x - 1) * _info.layout.spacing_right, 0f, (_info.grid_y - 1) * _info.layout.spacing_forward);
            var bounds = new Bounds(origin + size * 0.5f, size + new Vector3(1f, 65536f * _info.layout.height_step, 1f));

            var args = new GraphicsBuffer.IndirectDrawIndexedArgs[1];
            for (int lod = 0; lod < _info.lod_count; lod++)
            {
                uint count = list.count[lod];
                if (count == 0) continue;
                args[0] = new GraphicsBuffer.IndirectDrawIndexedArgs
                {
                    indexCountPerInstance = (uint)_indices[lod].count,
                    instanceCount = count,
                };
                d.args.SetData(args, 0, lod, 1);
                var block = d.blocks[lod];
                Bind(block, d, origin, (int)list.first[lod]);
                var rp = new RenderParams(_material)
                {
                    camera = cam,
                    worldBounds = bounds,
                    matProps = block,
                    layer = _owner.gameObject.layer,
                    shadowCastingMode = _owner.castShadows ? ShadowCastingMode.On : ShadowCastingMode.Off,
                    receiveShadows = true,
                };
                Graphics.RenderPrimitivesIndexedIndirect(rp, MeshTopology.Triangles, _indices[lod], d.args, 1, lod);
            }
        }

        static GraphicsBuffer s_Fallback;

        // Passes that draw the terrain material without the per-camera buffers (shadow, depth, previews) read zeros.
        static void BindFallbackBuffers()
        {
            if (s_Fallback == null)
            {
                s_Fallback = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 256, 16) { name = "AGES terrain fallback" };
                s_Fallback.SetData(new Vector4[256]);
                Application.quitting += () => { s_Fallback?.Release(); s_Fallback = null; };
#if UNITY_EDITOR
                UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += () => { s_Fallback?.Release(); s_Fallback = null; };
#endif
            }
            Shader.SetGlobalBuffer(k_Instances, s_Fallback);
            Shader.SetGlobalBuffer(k_SectionLod, s_Fallback);
        }

        void Bind(MaterialPropertyBlock b, CameraData d, Vector3 origin, int first)
        {
            var l = _info.layout;
            b.SetTexture(k_Height, _height);
            b.SetTexture(k_Weights, _weights);
            b.SetTexture(k_Visibility, _visibility);
            b.SetBuffer(k_Instances, d.instanceBuffer);
            b.SetBuffer(k_SectionLod, d.lodBuffer);
            b.SetInteger("_AgesFirstInstance", first);
            b.SetInteger("_AgesComponentsX", (int)l.components_x);
            b.SetInteger("_AgesComponentsY", (int)l.components_y);
            b.SetInteger("_AgesSubsections", (int)l.subsections);
            b.SetInteger("_AgesSubsectionVerts", (int)l.subsection_verts);
            b.SetInteger("_AgesLodCount", (int)_info.lod_count);
            b.SetInteger("_AgesLayerCount", (int)_info.layer_count);
            b.SetFloat("_AgesInvLodBlendRange", 1f / Mathf.Clamp(_owner.lodBlendRange, 0.01f, 1f));
            b.SetVector("_AgesOrigin", origin);
            b.SetVector("_AgesSpacing", new Vector4(l.spacing_right, l.spacing_forward, l.height_step, 0f));
            BindLayers(b);
        }

        void BindLayers(MaterialPropertyBlock b)
        {
            var asset = _owner.Asset;
            var tints = new Vector4[16];
            var parameters = new Vector4[16];
            for (int i = 0; i < 16; i++)
            {
                var layer = i < asset.LayerCount ? asset.layers[i] : null;
                tints[i] = layer != null ? (Vector4)layer.tint.linear : (Vector4)Color.gray.linear;
                parameters[i] = layer != null
                    ? new Vector4(1f / Mathf.Max(0.01f, layer.tiling), layer.smoothness, (float)layer.blend, layer.normal != null ? 1f : 0f)
                    : new Vector4(0.25f, 0.1f, 0f, 0f);
                b.SetTexture("_AgesAlbedo" + i, layer != null && layer.albedo != null ? layer.albedo : Texture2D.whiteTexture);
                b.SetTexture("_AgesNormal" + i, layer != null && layer.normal != null ? layer.normal : Texture2D.normalTexture);
                b.SetTexture("_AgesMask" + i, layer != null && layer.mask != null ? layer.mask : Texture2D.blackTexture);
            }
            b.SetVectorArray("_AgesLayerTint", tints);
            b.SetVectorArray("_AgesLayerParams", parameters);
        }

        void ReleaseCameras(bool destroyViews)
        {
            foreach (var d in _cameras.Values) d.Dispose();
            _cameras.Clear();
            if (!destroyViews) return;
            var h = TerrainSystem.Handle;
            if (h.IsAttached && _owner.IsCreated)
            {
                h.Complete();
                foreach (var v in _views.Values) h.Api.view_destroy(h.Context, _owner.Instance, v);
            }
            _views.Clear();
        }

        void ReleaseTextures()
        {
            for (int i = 0; i < MaxLods; i++)
            {
                _indices[i]?.Dispose();
                _indices[i] = null;
            }
            Destroy(_height);
            Destroy(_visibility);
            Destroy(_weights);
            _height = _visibility = null;
            _weights = null;
        }

        static void Destroy(UnityEngine.Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }

        public void Dispose()
        {
            ReleaseCameras(true);
            ReleaseTextures();
            Destroy(_material);
        }
    }
}
