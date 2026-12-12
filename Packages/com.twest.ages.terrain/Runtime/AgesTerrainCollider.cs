// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Terrain
{
    /// <summary>
    /// One MeshCollider per component, built from the library's collision data and
    /// rebuilt for the components an edit touches.
    /// </summary>
    [ExecuteAlways, RequireComponent(typeof(AgesTerrainComponent))]
    [AddComponentMenu("AGES/Terrain/Terrain Collider")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainComponent.png")]
    public sealed unsafe class AgesTerrainCollider : MonoBehaviour
    {
        [Tooltip("Collision level of detail: 0 = full resolution")] public int lod;

        AgesTerrainComponent _terrain;
        readonly List<MeshCollider> _colliders = new List<MeshCollider>();
        readonly List<Mesh> _meshes = new List<Mesh>();

        struct BakeJob : IJobParallelFor
        {
            [ReadOnly] public NativeArray<EntityId> meshes;
            public void Execute(int i) => Physics.BakeMesh(meshes[i], false);
        }

        void OnEnable()
        {
            _terrain = GetComponent<AgesTerrainComponent>();
            _terrain.Rebuilt += BuildAll;
            _terrain.Edited += OnEdited;
            BuildAll();
        }

        void OnDisable()
        {
            _terrain.Rebuilt -= BuildAll;
            _terrain.Edited -= OnEdited;
            Clear();
        }

        public void BuildAll()
        {
            Clear();
            if (!_terrain.IsCreated) return;
            var layout = _terrain.Info.layout;
            Build(0, 0, layout.components_x, layout.components_y);
        }

        void OnEdited(AgesTerrainDirty d)
        {
            if ((d.flags & (AgesTerrainH.AGES_TERRAIN_DIRTY_HEIGHTS | AgesTerrainH.AGES_TERRAIN_DIRTY_VISIBILITY)) == 0) return;
            Build(d.component_x0, d.component_y0, d.component_x1, d.component_y1);
        }

        void Build(uint x0, uint y0, uint x1, uint y1)
        {
            var h = TerrainSystem.Handle;
            var info = _terrain.Info;
            var ci = new AgesTerrainCollisionInfo { size = (uint)sizeof(AgesTerrainCollisionInfo), version = AgesTerrainH.AGES_TERRAIN_COLLISION_INFO_VERSION };
            uint level = (uint)Mathf.Clamp(lod, 0, (int)info.lod_count - 1);
            AgesCore.Check(h.Api.collision_info(h.Context, _terrain.Instance, level, &ci), "collision_info");
            Ensure((int)ci.component_count);

            int side = (int)ci.samples_per_side, cells = (int)ci.cells_per_side;
            var heights = new NativeArray<float>((int)ci.component_count * side * side, Allocator.TempJob);
            var materials = new NativeArray<byte>((int)ci.component_count * cells * cells, Allocator.TempJob);
            var heightView = AgesCore.View(heights);
            var materialView = AgesCore.View(materials);
            var changed = new List<int>();
            for (uint y = y0; y < y1; y++)
            {
                uint begin = y * info.layout.components_x + x0, end = y * info.layout.components_x + x1;
                AgesCore.Check(h.Api.collision_range(h.Context, _terrain.Instance, level, begin, end, &heightView, &materialView),
                               "collision_range");
                for (uint c = begin; c < end; c++)
                {
                    Fill((int)c, info, ci, heights, materials);
                    changed.Add((int)c);
                }
            }
            heights.Dispose();
            materials.Dispose();

            var ids = new NativeArray<EntityId>(changed.Count, Allocator.TempJob);
            for (int i = 0; i < changed.Count; i++) ids[i] = _meshes[changed[i]].GetEntityId();
            new BakeJob { meshes = ids }.Schedule(ids.Length, 1).Complete();
            ids.Dispose();
            foreach (int c in changed)
            {
                _colliders[c].sharedMesh = null; // force PhysX to take the new mesh
                if (_meshes[c].GetIndexCount(0) > 0) _colliders[c].sharedMesh = _meshes[c];
            }
        }

        void Fill(int component, in AgesTerrainInfo info, in AgesTerrainCollisionInfo ci,
                  NativeArray<float> heights, NativeArray<byte> materials)
        {
            int side = (int)ci.samples_per_side, cells = (int)ci.cells_per_side;
            int across = (int)info.layout.components_x;
            float quads = info.layout.subsections * (info.layout.subsection_verts - 1);
            var corner = new Vector3(component % across * quads * info.layout.spacing_right, 0f,
                                     component / across * quads * info.layout.spacing_forward);
            var vertices = new Vector3[side * side];
            for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++)
                    vertices[y * side + x] = corner + new Vector3(x * ci.spacing_right,
                        heights[component * side * side + y * side + x], y * ci.spacing_forward);
            var indices = new List<int>(cells * cells * 6);
            for (int y = 0; y < cells; y++)
                for (int x = 0; x < cells; x++)
                {
                    if (materials[component * cells * cells + y * cells + x] == AgesTerrainH.AGES_TERRAIN_HOLE_MATERIAL) continue;
                    int i00 = y * side + x, i10 = i00 + 1, i01 = i00 + side, i11 = i01 + 1;
                    indices.Add(i00); indices.Add(i11); indices.Add(i10);
                    indices.Add(i00); indices.Add(i01); indices.Add(i11);
                }
            var mesh = _meshes[component];
            mesh.Clear();
            mesh.indexFormat = side * side > 65535 ? UnityEngine.Rendering.IndexFormat.UInt32 : UnityEngine.Rendering.IndexFormat.UInt16;
            mesh.vertices = vertices;
            mesh.SetTriangles(indices, 0);
            _colliders[component].sharedMaterial = MaterialOf(component, cells, materials);
        }

        // The physics material of the component's most common layer.
        PhysicsMaterial MaterialOf(int component, int cells, NativeArray<byte> materials)
        {
            var asset = _terrain.Asset;
            var count = new int[256];
            int best = 0;
            for (int i = 0; i < cells * cells; i++)
            {
                int m = materials[component * cells * cells + i];
                count[m]++;
                if (m < asset.LayerCount && (count[m] > count[best] || best >= asset.LayerCount)) best = m;
            }
            return best < asset.LayerCount && asset.layers[best] != null ? asset.layers[best].physicsMaterial : null;
        }

        void Ensure(int count)
        {
            while (_colliders.Count < count)
            {
                var child = new GameObject($"Collision {_colliders.Count}") { hideFlags = HideFlags.HideAndDontSave };
                child.layer = gameObject.layer;
                child.transform.SetParent(transform, false);
                _colliders.Add(child.AddComponent<MeshCollider>());
                _meshes.Add(new Mesh { name = child.name, hideFlags = HideFlags.HideAndDontSave });
            }
        }

        void Clear()
        {
            foreach (var c in _colliders)
                if (c != null) Kill(c.gameObject);
            foreach (var m in _meshes)
                if (m != null) Kill(m);
            _colliders.Clear();
            _meshes.Clear();
        }

        static void Kill(Object o)
        {
            if (Application.isPlaying) Destroy(o);
            else DestroyImmediate(o);
        }
    }
}
