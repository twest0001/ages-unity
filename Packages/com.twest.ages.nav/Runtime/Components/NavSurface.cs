// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Nav
{
    public enum NavCollectFrom { Children, Scene }
    public enum NavGeometrySource { RenderMeshes, Colliders }

    /// <summary>
    /// The geometry a NavWorld is baked from: mesh renderers or colliders (box and
    /// mesh), plus every enabled NavArea and NavObstacle.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Navigation/Nav Surface")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed class NavSurface : MonoBehaviour
    {
        [Tooltip("Nav world this surface is baked into.")]
        public NavWorld world;
        [Tooltip("Collect geometry from this object's children only, or from the whole scene.")]
        public NavCollectFrom collectFrom = NavCollectFrom.Children;
        [Tooltip("Build from render meshes or from colliders.")]
        public NavGeometrySource source = NavGeometrySource.RenderMeshes;
        [Tooltip("Layers whose objects are included in the bake.")]
        public LayerMask layers = ~0;
        [Tooltip("Bake the navmesh when play starts.")]
        public bool buildOnStart;
        [Tooltip("Build tiles around nav invokers while playing.")]
        public bool buildAroundInvokers;

        readonly List<Bounds> _dirty = new List<Bounds>();

        public NavWorld World => world != null ? world : world = NavWorld.For(this);

        void Start()
        {
            if (Application.isPlaying && buildOnStart) Bake();
        }

        public void MarkDirty(Bounds bounds)
        {
            // Boxes that overlap are merged; distant ones stay apart, so that the tiles between them are not rebuilt.
            for (int i = 0; i < _dirty.Count; i++)
            {
                if (!_dirty[i].Intersects(bounds)) continue;
                bounds.Encapsulate(_dirty[i]);
                _dirty.RemoveAt(i);
                i = -1;  // the grown box may now reach an earlier one
            }
            _dirty.Add(bounds);
        }

        void LateUpdate()
        {
            if (!Application.isPlaying || World == null || !World.IsCreated) return;
            if (buildAroundInvokers) FollowInvokers();
            foreach (var region in _dirty) Rebuild(region);
            _dirty.Clear();
        }

        void FollowInvokers()
        {
            float step = World.agentType.TileSize * 0.5f;
            foreach (var invoker in NavInvoker.Live)
            {
                var p = invoker.transform.position;
                if ((p - invoker.builtAt).sqrMagnitude < step * step) continue;
                invoker.builtAt = p;
                MarkDirty(new Bounds(p, new Vector3(invoker.radius * 2f, invoker.radius * 2f, invoker.radius * 2f)));
            }
        }

        /// <summary>Builds every tile under the collected geometry.</summary>
        public AgesNavBuildResult Bake()
        {
            using var geometry = NavGeometry.Create(Allocator.TempJob);
            if (!Collect(geometry, out var bounds)) return default;
            return World.Build(geometry, bounds);
        }

        /// <summary>Rebuilds the tiles a box touches.</summary>
        public AgesNavBuildResult Rebuild(Bounds region)
        {
            using var geometry = NavGeometry.Create(Allocator.TempJob);
            Collect(geometry, out var bounds);
            // Keep the full height of the geometry so no floor is missed.
            if (bounds.size != Vector3.zero)
            {
                var min = region.min;
                var max = region.max;
                min.y = Mathf.Min(min.y, bounds.min.y);
                max.y = Mathf.Max(max.y, bounds.max.y);
                region.SetMinMax(min, max);
            }
            return World.Build(geometry, region);
        }

        /// <summary>Appends the geometry in world space. False if there are no triangles.</summary>
        public bool Collect(NavGeometry geometry, out Bounds bounds)
        {
            bounds = default;
            bool any = false;
            if (source == NavGeometrySource.RenderMeshes)
            {
                foreach (var filter in Find<MeshFilter>())
                {
                    if (!Included(filter.gameObject) || filter.sharedMesh == null) continue;
                    if (!filter.TryGetComponent(out MeshRenderer renderer) || !renderer.enabled) continue;
                    Add(geometry, filter.sharedMesh, filter.transform.localToWorldMatrix, ref bounds, ref any);
                }
            }
            else
            {
                foreach (var collider in Find<Collider>())
                {
                    if (!Included(collider.gameObject) || !collider.enabled || collider.isTrigger) continue;
                    if (collider is MeshCollider mesh && mesh.sharedMesh != null)
                        Add(geometry, mesh.sharedMesh, mesh.transform.localToWorldMatrix, ref bounds, ref any);
                    else if (collider is BoxCollider box)
                        AddBox(geometry, box, ref bounds, ref any);
                }
            }
            // Searched for, not registered: OnEnable does not run in Edit Mode, where bakes happen.
            foreach (var volume in FindObjectsByType<NavVolume>(FindObjectsInactive.Exclude))
                if (volume.enabled && volume.gameObject.scene == gameObject.scene)
                    geometry.volumes.Add(volume.ToVolume());
            return any;
        }

        IEnumerable<T> Find<T>() where T : Component
        {
            if (collectFrom == NavCollectFrom.Children) return GetComponentsInChildren<T>();
            var found = new List<T>();
            foreach (var root in gameObject.scene.GetRootGameObjects()) found.AddRange(root.GetComponentsInChildren<T>());
            return found;
        }

        bool Included(GameObject go) =>
            (layers.value & (1 << go.layer)) != 0 && go.GetComponentInParent<NavAgent>() == null &&
            go.GetComponentInParent<NavObstacle>() == null;

        static void Add(NavGeometry g, Mesh mesh, Matrix4x4 toWorld, ref Bounds bounds, ref bool any)
        {
            if (!mesh.isReadable && Application.isPlaying)
            {
                Debug.LogWarning($"[ages nav] {mesh.name} is not readable; enable Read/Write to bake it at run time", mesh);
                return;
            }
            var vertices = mesh.vertices;
            uint first = (uint)g.vertices.Length;
            foreach (var v in vertices) AddVertex(g, toWorld.MultiplyPoint3x4(v), ref bounds, ref any);
            bool mirrored = toWorld.determinant < 0f;
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                var t = mesh.GetTriangles(s);
                for (int i = 0; i + 2 < t.Length; i += 3)
                {
                    g.indices.Add(first + (uint)t[i]);
                    g.indices.Add(first + (uint)t[mirrored ? i + 2 : i + 1]);
                    g.indices.Add(first + (uint)t[mirrored ? i + 1 : i + 2]);
                }
            }
        }

        static void AddVertex(NavGeometry g, Vector3 p, ref Bounds bounds, ref bool any)
        {
            g.vertices.Add(p.ToAges());
            if (any) bounds.Encapsulate(p);
            else bounds = new Bounds(p, Vector3.zero);
            any = true;
        }

        // Corner i has x from bit 0, y from bit 1, z from bit 2; faces wind outward.
        static readonly int[] s_BoxTriangles =
        {
            2, 6, 7, 2, 7, 3,   0, 1, 5, 0, 5, 4,   0, 4, 6, 0, 6, 2,
            1, 3, 7, 1, 7, 5,   0, 2, 3, 0, 3, 1,   4, 5, 7, 4, 7, 6,
        };

        static void AddBox(NavGeometry g, BoxCollider box, ref Bounds bounds, ref bool any)
        {
            var toWorld = box.transform.localToWorldMatrix;
            uint first = (uint)g.vertices.Length;
            for (int i = 0; i < 8; i++)
            {
                var corner = new Vector3((i & 1) != 0 ? 0.5f : -0.5f, (i & 2) != 0 ? 0.5f : -0.5f, (i & 4) != 0 ? 0.5f : -0.5f);
                AddVertex(g, toWorld.MultiplyPoint3x4(box.center + Vector3.Scale(corner, box.size)), ref bounds, ref any);
            }
            bool mirrored = toWorld.determinant < 0f;
            for (int i = 0; i < s_BoxTriangles.Length; i += 3)
            {
                g.indices.Add(first + (uint)s_BoxTriangles[i]);
                g.indices.Add(first + (uint)s_BoxTriangles[mirrored ? i + 2 : i + 1]);
                g.indices.Add(first + (uint)s_BoxTriangles[mirrored ? i + 1 : i + 2]);
            }
        }
    }
}
