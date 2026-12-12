// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Terrain
{
    /// <summary>
    /// One terrain in the scene: owns the native instance and its GPU resources and
    /// draws it for every game and scene camera. The transform's position is the
    /// terrain origin; rotation and scale are ignored.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Terrain/Terrain")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainComponent.png")]
    public sealed unsafe class AgesTerrainComponent : MonoBehaviour
    {
        [Tooltip("Terrain asset this component draws and edits.")]
        [SerializeField] AgesTerrainAsset asset;
        [Tooltip("Shader used to draw the terrain.")]
        [SerializeField] Shader shader;
        [Header("Level of detail")]
        [Tooltip("Screen size, as a fraction of the view, at which the most detailed level of detail is still used.")]
        public float lod0ScreenSize = 0.5f;
        [Tooltip("How the first level of detail spreads over distance; higher keeps it longer.")]
        public float lod0Distribution = 1.25f;
        [Tooltip("How the other levels of detail spread over distance; higher keeps each one longer.")]
        public float lodDistribution = 3f;
        [Tooltip("Size of the blend zone between detail levels, 0.01 to 1; larger blends over a longer distance.")]
        [Range(0.01f, 1f)] public float lodBlendRange = 0.1f;
        [Tooltip("Level of detail to use everywhere; -1 chooses by distance.")]
        public int forcedLod = -1;
        [Tooltip("Multiplier on the distances at which levels of detail change; above 1 keeps detail further away.")]
        public float lodDistanceScale = 1f;
        [Header("Rendering")]
        [Tooltip("Let the terrain cast shadows.")]
        public bool castShadows = true;

        AgesTerrainInst _inst;
        ulong _assetId;
        TerrainRenderer _renderer;
        Vector3 _origin;

        public AgesTerrainAsset Asset => asset;
        public bool IsCreated => _inst.id != 0;
        public AgesTerrainInst Instance => _inst;

        /// <summary>Raised after samples changed, with the dirty components.</summary>
        public event Action<AgesTerrainDirty> Edited;
        /// <summary>Raised when everything must be rebuilt (create, hot-swap).</summary>
        public event Action Rebuilt;

        public void SetAsset(AgesTerrainAsset value)
        {
            if (asset == value && IsCreated) return;
            Release();
            asset = value;
            if (isActiveAndEnabled) Create();
        }

        void OnEnable()
        {
            TerrainSystem.Swapped += OnSwapped;
            TerrainSystem.Closed += OnClosed;
            RenderPipelineManager.beginCameraRendering += OnBeginCamera;
            Create();
        }

        void OnDisable()
        {
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            TerrainSystem.Swapped -= OnSwapped;
            TerrainSystem.Closed -= OnClosed;
            Release();
        }

        void OnValidate()
        {
            if (!IsCreated) return;
            var h = TerrainSystem.Handle;
            h.Complete();
            var lod = LodSettings;
            h.Api.set_lod_settings(h.Context, _inst, &lod);
        }

        AgesTerrainLodSettings LodSettings => new AgesTerrainLodSettings
        {
            lod0_screen_size = Mathf.Max(0.001f, lod0ScreenSize),
            lod0_distribution = lod0Distribution,
            lod_distribution = lodDistribution,
            lod_blend_range = Mathf.Clamp(lodBlendRange, 0.01f, 1f),
            forced_lod = forcedLod,
            max_lod = -1,
        };

        void Create()
        {
            if (IsCreated || asset == null || !asset.IsValidLayout || !TerrainSystem.TryOpen(out var h)) return;
            h.Complete();
            _assetId = asset.Id;
            TerrainSystem.AcquireAsset(asset);
            _origin = transform.position;
            var desc = new AgesTerrainDesc
            {
                size = (uint)sizeof(AgesTerrainDesc),
                version = AgesTerrainH.AGES_TERRAIN_DESC_VERSION,
                asset_id = _assetId,
                origin = ToNative(_origin),
                lod = LodSettings,
            };
            AgesTerrainInst inst;
            int r = h.Api.terrain_create(h.Context, &desc, &inst);
            if (r < 0)
            {
                TerrainSystem.ReleaseAsset(_assetId);
                AgesCore.Check(r, $"terrain_create({name})");
            }
            _inst = inst;
            SetLayers();
            _renderer = new TerrainRenderer(this, shader != null ? shader : Shader.Find("AGES/Terrain"));
            _renderer.RebuildAll();
            Rebuilt?.Invoke();
        }

        void SetLayers()
        {
            int count = asset.LayerCount;
            if (count == 0) return;
            var layers = stackalloc AgesTerrainLayerDesc[count];
            for (int i = 0; i < count; i++)
            {
                var l = asset.layers[i];
                layers[i] = new AgesTerrainLayerDesc
                {
                    name_id = l != null ? AgesCore.NameId(l.name) : 0u,
                    blend = l != null ? (int)l.blend : 0,
                    flags = l != null && l.noWeightBlend ? AgesTerrainH.AGES_TERRAIN_LAYER_NO_WEIGHT_BLEND : 0u,
                };
            }
            var h = TerrainSystem.Handle;
            AgesCore.Check(h.Api.set_layers(h.Context, _inst, layers, (uint)count), "set_layers");
        }

        void Release()
        {
            _renderer?.Dispose();
            _renderer = null;
            var h = TerrainSystem.Handle;
            if (IsCreated && h.IsAttached)
            {
                h.Complete();
                h.Api.terrain_destroy(h.Context, _inst);
                TerrainSystem.ReleaseAsset(_assetId);
            }
            _inst = default;
        }

        // The library recreated this instance from its state blob under the same handle.
        void OnSwapped()
        {
            if (!IsCreated) return;
            _renderer?.RebuildAll();
            Rebuilt?.Invoke();
        }

        void OnClosed()
        {
            _renderer?.Dispose();
            _renderer = null;
            _inst = default;
        }

        void Update()
        {
            if (!IsCreated || transform.position == _origin) return;
            _origin = transform.position;
            var h = TerrainSystem.Handle;
            h.Complete();
            var o = ToNative(_origin);
            h.Api.set_origin(h.Context, _inst, &o);
            Rebuilt?.Invoke();
        }

        void OnBeginCamera(ScriptableRenderContext context, Camera cam)
        {
            if (_renderer == null || cam.cameraType == CameraType.Preview || cam.cameraType == CameraType.Reflection) return;
            if ((cam.cullingMask & (1 << gameObject.layer)) == 0) return;
            _renderer.Draw(cam);
        }

        internal static AgesVec3 ToNative(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        internal static Vector3 FromNative(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        // ---- queries and edits ----------------------------------------------

        public AgesTerrainInfo Info
        {
            get
            {
                var info = new AgesTerrainInfo { size = (uint)sizeof(AgesTerrainInfo), version = AgesTerrainH.AGES_TERRAIN_INFO_VERSION };
                var h = TerrainSystem.Handle;
                if (IsCreated) AgesCore.Check(h.Api.terrain_info(h.Context, _inst, &info), "terrain_info");
                return info;
            }
        }

        /// <summary>Surface point, normal and layer under or over a world position.</summary>
        public bool TrySample(Vector3 position, out AgesTerrainSample sample)
        {
            sample = default;
            if (!IsCreated) return false;
            var p = ToNative(position);
            var h = TerrainSystem.Handle;
            fixed (AgesTerrainSample* s = &sample)
                AgesCore.Check(h.Api.sample_range(h.Context, _inst, &p, 0, 1, s), "sample_range");
            return (sample.flags & AgesTerrainH.AGES_TERRAIN_SAMPLE_INSIDE) != 0;
        }

        public bool Raycast(Ray ray, float maxDistance, out AgesTerrainHit hit)
        {
            hit = default;
            if (!IsCreated) return false;
            var r = new AgesTerrainRay { origin = ToNative(ray.origin), direction = ToNative(ray.direction), max_distance = maxDistance };
            var h = TerrainSystem.Handle;
            fixed (AgesTerrainHit* o = &hit)
                AgesCore.Check(h.Api.raycast_range(h.Context, _inst, &r, 0, 1, o), "raycast_range");
            return (hit.flags & AgesTerrainH.AGES_TERRAIN_HIT) != 0;
        }

        /// <summary>Applies a brush. size and version are filled in.</summary>
        public AgesTerrainDirty Apply(AgesTerrainBrush brush)
        {
            AgesTerrainDirty dirty = default;
            if (!IsCreated) return dirty;
            brush.size = (uint)sizeof(AgesTerrainBrush);
            brush.version = AgesTerrainH.AGES_TERRAIN_BRUSH_VERSION;
            var h = TerrainSystem.Handle;
            h.Complete();
            AgesCore.Check(h.Api.edit_apply(h.Context, _inst, &brush, &dirty), "edit_apply");
            OnEdited(dirty);
            return dirty;
        }

        /// <summary>Copies a rectangle of one data plane (for undo and export).</summary>
        public byte[] ReadRegion(int kind, uint layer, AgesTerrainRect rect)
        {
            int elem = kind == AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS ? 2 : 1;
            var data = new byte[checked((int)(rect.width * rect.height) * elem)];
            var h = TerrainSystem.Handle;
            fixed (byte* p = data)
            {
                var view = new AgesView { data = p, count = rect.width * rect.height, stride = (uint)elem };
                AgesCore.Check(h.Api.region_read(h.Context, _inst, kind, layer, &rect, &view), "region_read");
            }
            return data;
        }

        public AgesTerrainDirty WriteRegion(int kind, uint layer, AgesTerrainRect rect, byte[] data)
        {
            int elem = kind == AgesTerrainH.AGES_TERRAIN_REGION_HEIGHTS ? 2 : 1;
            AgesTerrainDirty dirty = default;
            var h = TerrainSystem.Handle;
            h.Complete();
            fixed (byte* p = data)
            {
                var view = new AgesCview { data = p, count = (ulong)(data.Length / elem), stride = (uint)elem };
                AgesCore.Check(h.Api.region_write(h.Context, _inst, kind, layer, &rect, &view, &dirty), "region_write");
            }
            OnEdited(dirty);
            return dirty;
        }

        public void Revert()
        {
            if (!IsCreated) return;
            var h = TerrainSystem.Handle;
            h.Complete();
            AgesTerrainDirty dirty;
            AgesCore.Check(h.Api.revert(h.Context, _inst, &dirty), "revert");
            OnEdited(dirty);
        }

        void OnEdited(in AgesTerrainDirty dirty)
        {
            if (dirty.flags == 0) return;
            _renderer?.Rebuild(dirty);
            Edited?.Invoke(dirty);
        }
    }
}
