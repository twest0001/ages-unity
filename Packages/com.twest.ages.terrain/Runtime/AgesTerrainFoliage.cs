// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Terrain
{
    /// <summary>
    /// Procedural foliage over a whole AGES terrain: the library simulates a few
    /// tiles, spreads them over the terrain and filters them; this component keeps
    /// the instances and draws them. Regenerated when the terrain is rebuilt and
    /// from the context menu (brush edits do not move plants).
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent, RequireComponent(typeof(AgesTerrainComponent))]
    [AddComponentMenu("AGES/Terrain/Terrain Foliage")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainComponent.png")]
    public sealed unsafe class AgesTerrainFoliage : MonoBehaviour
    {
        [Serializable]
        public sealed class PlantType
        {
            [Tooltip("Mesh drawn for each plant of this type.")]
            public Mesh mesh;
            [Tooltip("Needs GPU instancing enabled")] public Material material;
            [Tooltip("Painted layer the plant needs; -1 = any ground")] public int layer = -1;
            [Tooltip("Initial seeds per 100 square meters")] public float density = 1f;
            [Tooltip("Collision and shade radius in meters at scale 1")] public float radius = 1f;
            [Tooltip("Scale from young to old")] public Vector2 scale = new Vector2(1f, 3f);
            [Tooltip("Whether plants of this type cast shadows.")]
            public ShadowCastingMode shadows = ShadowCastingMode.On;
        }

        const int MaxPerDraw = 1023;
        const int BufferTooSmall = -4; // AGES_ERR_BUFFER_TOO_SMALL

        [Tooltip("Plant types that are spread over the terrain.")]
        public List<PlantType> types = new List<PlantType>();
        [Tooltip("Random seed; the same seed gives the same plant placement.")]
        public int seed = 42;
        [Tooltip("Side of one simulated tile in meters")] public float tileSize = 100f;

        AgesTerrainComponent _terrain;
        ulong _instance;
        bool _dirty = true;
        readonly List<(PlantType type, Matrix4x4[] matrices)> _batches = new List<(PlantType, Matrix4x4[])>();

        [ContextMenu("Regenerate")]
        public void Regenerate() => _dirty = true;

        void OnEnable()
        {
            _terrain = GetComponent<AgesTerrainComponent>();
            _terrain.Rebuilt += Regenerate;
            RenderPipelineManager.beginCameraRendering += OnBeginCamera;
            _dirty = true;
        }

        void OnDisable()
        {
            _terrain.Rebuilt -= Regenerate;
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            _batches.Clear();
        }

        void OnValidate() => _dirty = true;

        void Generate()
        {
            _dirty = false;
            _instance = _terrain.Instance.id;
            _batches.Clear();
            var h = TerrainSystem.Handle;
            h.Complete();

            int layers = _terrain.Asset.LayerCount;
            var used = new List<PlantType>();
            var native = new List<AgesTerrainFoliageTypeDesc>();
            foreach (var t in types)
            {
                if (used.Count >= AgesTerrainH.AGES_TERRAIN_MAX_FOLIAGE_TYPES) break;
                if (t == null || t.mesh == null || t.material == null || t.layer >= layers) continue;
                AgesTerrainFoliageTypeDesc n;
                AgesCore.Check(h.Api.default_foliage_type(h.Context, &n), "default_foliage_type");
                if (t.layer >= 0) n.layer = (uint)t.layer;
                n.initial_seed_density = Mathf.Max(0f, t.density);
                n.collision_radius = n.shade_radius = Mathf.Max(0f, t.radius);
                n.procedural_scale_min = Mathf.Max(0f, t.scale.x);
                n.procedural_scale_max = Mathf.Max(0f, t.scale.y);
                used.Add(t);
                native.Add(n);
            }
            if (used.Count == 0) return;

            var sim = new AgesTerrainFoliageSimDesc
            {
                size = (uint)sizeof(AgesTerrainFoliageSimDesc),
                version = AgesTerrainH.AGES_TERRAIN_FOLIAGE_SIM_VERSION,
            };
            AgesCore.Check(h.Api.default_foliage_sim(h.Context, &sim), "default_foliage_sim");
            sim.random_seed = seed;
            sim.tile_size = Mathf.Max(1f, tileSize);

            var descs = native.ToArray();
            fixed (AgesTerrainFoliageTypeDesc* d = descs)
            {
                uint count = 0;
                var none = default(AgesView);
                int r = h.Api.foliage_simulate(h.Context, d, (uint)descs.Length, &sim, &none, &count);
                if (r != BufferTooSmall) { AgesCore.Check(r, "foliage_simulate"); return; }
                var seeds = new AgesTerrainFoliageSeed[count];
                fixed (AgesTerrainFoliageSeed* s = seeds)
                {
                    var view = new AgesView { data = s, count = count, stride = (uint)sizeof(AgesTerrainFoliageSeed) };
                    AgesCore.Check(h.Api.foliage_simulate(h.Context, d, (uint)descs.Length, &sim, &view, &count),
                        "foliage_simulate");
                    Place(used, d, new AgesCview { data = s, count = count, stride = view.stride }, &sim);
                }
            }
        }

        void Place(List<PlantType> used, AgesTerrainFoliageTypeDesc* descs, AgesCview seeds, AgesTerrainFoliageSimDesc* sim)
        {
            var h = TerrainSystem.Handle;
            var layout = _terrain.Info.layout;
            float quads = layout.subsections * (layout.subsection_verts - 1);
            var region = new AgesTerrainFoliageRegion
            {
                size = (uint)sizeof(AgesTerrainFoliageRegion),
                version = AgesTerrainH.AGES_TERRAIN_FOLIAGE_REGION_VERSION,
                max_right = layout.components_x * quads * layout.spacing_right,
                max_forward = layout.components_y * quads * layout.spacing_forward,
            };
            uint count = 0;
            var none = default(AgesView);
            int r = h.Api.foliage_place(h.Context, _terrain.Instance, descs, (uint)used.Count, &seeds, sim, &region,
                &none, &count);
            if (r != BufferTooSmall) { AgesCore.Check(r, "foliage_place"); return; }
            var placed = new AgesTerrainFoliageInstance[count];
            fixed (AgesTerrainFoliageInstance* p = placed)
            {
                var view = new AgesView { data = p, count = count, stride = (uint)sizeof(AgesTerrainFoliageInstance) };
                AgesCore.Check(h.Api.foliage_place(h.Context, _terrain.Instance, descs, (uint)used.Count, &seeds, sim,
                    &region, &view, &count), "foliage_place");
            }

            var lists = new List<Matrix4x4>[used.Count];
            for (int i = 0; i < lists.Length; i++) lists[i] = new List<Matrix4x4>();
            for (int i = 0; i < count; i++)
            {
                var t = placed[i].transform;
                lists[placed[i].type].Add(Matrix4x4.TRS(AgesTerrainComponent.FromNative(t.pos),
                    new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w), AgesTerrainComponent.FromNative(t.scale)));
            }
            for (int i = 0; i < lists.Length; i++)
                if (lists[i].Count > 0) _batches.Add((used[i], lists[i].ToArray()));
        }

        void OnBeginCamera(ScriptableRenderContext context, Camera cam)
        {
            if (cam.cameraType != CameraType.Game && cam.cameraType != CameraType.SceneView) return;
            if ((cam.cullingMask & (1 << gameObject.layer)) == 0 || !_terrain.IsCreated) return;
            if (_dirty || _terrain.Instance.id != _instance) Generate();

            foreach (var (type, matrices) in _batches)
            {
                if (type.mesh == null || type.material == null) continue;
                var parameters = new RenderParams(type.material)
                {
                    camera = cam,
                    layer = gameObject.layer,
                    shadowCastingMode = type.shadows,
                    receiveShadows = true,
                };
                for (int start = 0; start < matrices.Length; start += MaxPerDraw)
                    Graphics.RenderMeshInstanced(parameters, type.mesh, 0, matrices,
                        Mathf.Min(MaxPerDraw, matrices.Length - start), start);
            }
        }
    }
}
