// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Terrain
{
    /// <summary>
    /// Procedural grass on an AGES terrain. The library chooses which cells exist
    /// around the camera and places the instances; this component caches and draws
    /// them. Cells stream around Camera.main in Play mode and around the Scene view
    /// camera otherwise (batch mode renders
    /// stream around Camera.main too).
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent, RequireComponent(typeof(AgesTerrainComponent))]
    [AddComponentMenu("AGES/Terrain/Terrain Grass")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainComponent.png")]
    public sealed unsafe class AgesTerrainGrass : MonoBehaviour
    {
        [Serializable]
        public sealed class Variety
        {
            [Tooltip("Mesh drawn for each blade or tuft of this variety.")]
            public Mesh mesh;
            [Tooltip("Needs GPU instancing enabled")] public Material material;
            [Tooltip("Painted layer whose weight is the density")] public int layer;
            [Tooltip("Instances per 100 square meters")] public float density = 400f;
            [Tooltip("Distance in meters beyond which this variety is not drawn; lower is cheaper.")]
            public float cullDistance = 100f;
            [Tooltip("Uniform scale range")] public Vector2 scale = Vector2.one;
            [Tooltip("Whether this variety casts shadows.")]
            public ShadowCastingMode shadows = ShadowCastingMode.Off;
        }

        const int MaxPerDraw = 1023;

        [Tooltip("Grass varieties that are spread over the terrain.")]
        public List<Variety> varieties = new List<Variety>();
        [Tooltip("Cells built per frame; 0 = all at once")] public int cellsPerFrame = 8;

        AgesTerrainComponent _terrain;
        ulong _instance;
        AgesTerrainView _view;
        Vector3 _origin;
        bool _dirty = true;
        readonly Dictionary<(uint, uint, uint, uint), Matrix4x4[]> _cells =
            new Dictionary<(uint, uint, uint, uint), Matrix4x4[]>();
        readonly List<Variety> _active = new List<Variety>();
        AgesTerrainGrassCell[] _build = new AgesTerrainGrassCell[1024];
        AgesTerrainGrassCell[] _drop = new AgesTerrainGrassCell[1024];

        /// <summary>Call after changing the varieties from a script.</summary>
        public void Refresh() => _dirty = true;

        void OnEnable()
        {
            _terrain = GetComponent<AgesTerrainComponent>();
            _dirty = true;
            RenderPipelineManager.beginCameraRendering += OnBeginCamera;
            TerrainSystem.Closed += Forget;
        }

        void OnDisable()
        {
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            TerrainSystem.Closed -= Forget;
            var h = TerrainSystem.Handle;
            if (_view.id != 0 && _terrain.IsCreated && _terrain.Instance.id == _instance && h.IsAttached)
            {
                h.Complete();
                h.Api.view_destroy(h.Context, _terrain.Instance, _view);
                h.Api.grass_set_varieties(h.Context, _terrain.Instance, null, 0);
            }
            Forget();
        }

        // Every native handle is gone.
        void Forget()
        {
            _view = default;
            _instance = 0;
            _cells.Clear();
        }

        void OnValidate() => _dirty = true;

        // A new instance, moved origin or changed settings: start over.
        bool Prepare()
        {
            if (!_terrain.IsCreated) return false;
            var h = TerrainSystem.Handle;
            if (_terrain.Instance.id != _instance)
            {
                h.Complete();
                var viewDesc = new AgesTerrainViewDesc
                {
                    size = (uint)sizeof(AgesTerrainViewDesc),
                    version = AgesTerrainH.AGES_TERRAIN_VIEW_DESC_VERSION,
                };
                AgesTerrainView view;
                if (h.Api.view_create(h.Context, _terrain.Instance, &viewDesc, &view) < 0) return false;
                _view = view;
                _instance = _terrain.Instance.id;
                _dirty = true;
            }
            if (_origin != _terrain.transform.position)
            {
                _origin = _terrain.transform.position;
                _dirty = true;
            }
            if (!_dirty) return true;

            _dirty = false;
            _cells.Clear();
            _active.Clear();
            var native = stackalloc AgesTerrainGrassVariety[(int)AgesTerrainH.AGES_TERRAIN_MAX_GRASS_VARIETIES];
            int layers = _terrain.Asset.LayerCount;
            h.Complete();
            foreach (var v in varieties)
            {
                if (_active.Count >= AgesTerrainH.AGES_TERRAIN_MAX_GRASS_VARIETIES) break;
                if (v == null || v.mesh == null || v.material == null || v.layer < 0 || v.layer >= layers) continue;
                AgesTerrainGrassVariety n;
                AgesCore.Check(h.Api.default_grass_variety(h.Context, &n), "default_grass_variety");
                n.layer = (uint)v.layer;
                n.density = Mathf.Max(0f, v.density);
                n.start_cull_distance = n.end_cull_distance = Mathf.Max(0f, v.cullDistance);
                n.scale_right_min = n.scale_forward_min = n.scale_up_min = v.scale.x;
                n.scale_right_max = n.scale_forward_max = n.scale_up_max = v.scale.y;
                n.seed = (uint)_active.Count;
                native[_active.Count] = n;
                _active.Add(v);
            }
            AgesCore.Check(h.Api.grass_set_varieties(h.Context, _terrain.Instance, native, (uint)_active.Count),
                "grass_set_varieties");
            return true;
        }

        void Stream(Camera cam)
        {
            var h = TerrainSystem.Handle;
            h.Complete();
            var p = new AgesTerrainGrassView
            {
                size = (uint)sizeof(AgesTerrainGrassView),
                version = AgesTerrainH.AGES_TERRAIN_GRASS_VIEW_VERSION,
                position = AgesTerrainComponent.ToNative(cam.transform.position),
                density_scale = 1f,
                cull_distance_scale = 1f,
                build_budget = (uint)Mathf.Max(0, cellsPerFrame),
            };
            uint builds = 0, drops = 0;
            int r;
            fixed (AgesTerrainGrassCell* b = _build)
            fixed (AgesTerrainGrassCell* d = _drop)
            {
                uint stride = (uint)sizeof(AgesTerrainGrassCell);
                var build = new AgesView { data = b, count = (ulong)_build.Length, stride = stride };
                var drop = new AgesView { data = d, count = (ulong)_drop.Length, stride = stride };
                r = h.Api.grass_update(h.Context, _terrain.Instance, _view, &p, &build, &builds, &drop, &drops);
            }
            if (r == BufferTooSmall)
            {
                // Nothing changed natively: grow and ask again next frame.
                _build = new AgesTerrainGrassCell[Mathf.Max((int)builds, _build.Length * 2)];
                _drop = new AgesTerrainGrassCell[Mathf.Max((int)drops, _drop.Length * 2)];
                return;
            }
            AgesCore.Check(r, "grass_update");

            for (int i = 0; i < drops; i++) _cells.Remove(Key(_drop[i]));
            for (int i = 0; i < builds; i++) Build(_build[i]);
        }

        const int BufferTooSmall = -4; // AGES_ERR_BUFFER_TOO_SMALL

        static (uint, uint, uint, uint) Key(in AgesTerrainGrassCell c) => (c.component, c.variety, c.sub_x, c.sub_y);

        void Build(AgesTerrainGrassCell cell)
        {
            var h = TerrainSystem.Handle;
            AgesTerrainGrassInfo info;
            AgesCore.Check(h.Api.grass_info(h.Context, _terrain.Instance, cell.variety, &info), "grass_info");
            if (info.max_per_cell == 0) return;
            var transforms = new AgesTransform[info.max_per_cell];
            uint count = 0;
            fixed (AgesTransform* t = transforms)
                AgesCore.Check(h.Api.grass_build_range(h.Context, _terrain.Instance, &cell, 0, 1, info.max_per_cell, t,
                    &count), "grass_build_range");
            var matrices = new Matrix4x4[count];
            for (int i = 0; i < count; i++)
            {
                var t = transforms[i];
                matrices[i] = Matrix4x4.TRS(AgesTerrainComponent.FromNative(t.pos),
                    new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w), AgesTerrainComponent.FromNative(t.scale));
            }
            _cells[Key(cell)] = matrices;
        }

        void OnBeginCamera(ScriptableRenderContext context, Camera cam)
        {
            if (cam.cameraType != CameraType.Game && cam.cameraType != CameraType.SceneView) return;
            if ((cam.cullingMask & (1 << gameObject.layer)) == 0 || !Prepare()) return;
            bool streams = Application.isPlaying || Application.isBatchMode ? cam == Camera.main : cam.cameraType == CameraType.SceneView;
            if (streams) Stream(cam);

            foreach (var pair in _cells)
            {
                int variety = (int)pair.Key.Item2;
                if (variety >= _active.Count || pair.Value.Length == 0) continue;
                var v = _active[variety];
                if (v.mesh == null || v.material == null) continue;
                var parameters = new RenderParams(v.material)
                {
                    camera = cam,
                    layer = gameObject.layer,
                    shadowCastingMode = v.shadows,
                    receiveShadows = true,
                };
                for (int start = 0; start < pair.Value.Length; start += MaxPerDraw)
                    Graphics.RenderMeshInstanced(parameters, v.mesh, 0, pair.Value,
                        Mathf.Min(MaxPerDraw, pair.Value.Length - start), start);
            }
        }
    }
}
