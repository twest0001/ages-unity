// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Stream.Editor
{
    /// <summary>One streaming object: a scene root, or a StreamUnit subtree detached from its parent.</summary>
    internal sealed class Unit
    {
        public GameObject go;
        /// <summary>Sibling-index path in the source scene; the stable order and identity of the unit.</summary>
        public string path;
        public string label;
        public bool hasBounds;
        public Bounds bounds;
        public bool alwaysLoaded;
        public int grid;
        public int proxyLayer = -1;
        public StreamLayer[] layers = System.Array.Empty<StreamLayer>();
        public ulong signature;
        public long vertices;
    }

    /// <summary>Step 1 of the split: the units of the (working copy of the) source scene.</summary>
    internal static class ObjectCollector
    {
        public static List<Unit> Collect(Scene scene, List<AgesIssue> issues)
        {
            var nested = new List<(StreamUnit unit, string path)>();
            var roots = scene.GetRootGameObjects();
            var rootPaths = new Dictionary<GameObject, string>();
            var folders = new HashSet<GameObject>();
            for (int i = 0; i < roots.Length; i++)
            {
                rootPaths[roots[i]] = i.ToString("d6");
                foreach (var u in roots[i].GetComponentsInChildren<StreamUnit>(true))
                {
                    if (u.gameObject == roots[i]) continue;
                    if (PrefabUtility.IsPartOfPrefabInstance(u) && !PrefabUtility.IsOutermostPrefabInstanceRoot(u.gameObject))
                    {
                        issues.Add(AgesIssue.Warning(
                            $"'{u.name}' is a Stream Unit inside a prefab instance and cannot be detached; it streams with '{roots[i].name}'."));
                        continue;
                    }
                    nested.Add((u, PathOf(u.transform, i)));
                    folders.Add(roots[i]);
                }
            }

            // Detach deepest last, so a unit nested in another unit ends up on its own.
            foreach (var (u, _) in nested) u.transform.SetParent(null, true);

            var units = new List<Unit>();
            foreach (var r in roots)
            {
                // An organisational root that only held units disappears.
                if (folders.Contains(r) && r.transform.childCount == 0 && r.GetComponents<Component>().Length == 1)
                {
                    Object.DestroyImmediate(r);
                    continue;
                }
                units.Add(new Unit { go = r, path = rootPaths[r], label = r.name });
            }
            foreach (var (u, path) in nested) units.Add(new Unit { go = u.gameObject, path = path, label = u.name });
            units.Sort((a, b) => string.CompareOrdinal(a.path, b.path));
            foreach (var u in units) Measure(u);
            return units;
        }

        static string PathOf(Transform t, int rootIndex)
        {
            var parts = new List<int>();
            for (; t.parent != null; t = t.parent) parts.Add(t.GetSiblingIndex());
            var b = new StringBuilder(rootIndex.ToString("d6"));
            for (int i = parts.Count - 1; i >= 0; i--) b.Append('/').Append(parts[i].ToString("d6"));
            return b.ToString();
        }

        static void Measure(Unit u)
        {
            foreach (var r in u.go.GetComponentsInChildren<Renderer>(true))
            {
                var mesh = MeshOf(r);
                if (mesh != null) u.vertices += mesh.vertexCount;
                var b = r.bounds;
                if (b.size == Vector3.zero)
                {
                    if (mesh == null) continue;
                    b = TransformBounds(r.transform.localToWorldMatrix, mesh.bounds);
                }
                Add(u, b);
            }
            foreach (var c in u.go.GetComponentsInChildren<Collider>(true))
            {
                if (c.enabled && c.gameObject.activeInHierarchy) { Add(u, c.bounds); continue; }
                var m = c.transform.localToWorldMatrix;
                switch (c)
                {
                    case BoxCollider box: Add(u, TransformBounds(m, new Bounds(box.center, box.size))); break;
                    case SphereCollider s: Add(u, TransformBounds(m, new Bounds(s.center, Vector3.one * (s.radius * 2)))); break;
                    case CapsuleCollider k:
                        Add(u, TransformBounds(m, new Bounds(k.center, Vector3.one * Mathf.Max(k.height, k.radius * 2)))); break;
                    case MeshCollider mc when mc.sharedMesh != null: Add(u, TransformBounds(m, mc.sharedMesh.bounds)); break;
                }
            }
            foreach (var t in u.go.GetComponentsInChildren<Terrain>(true))
            {
                if (t.terrainData == null) continue;
                var b = t.terrainData.bounds;
                Add(u, new Bounds(t.transform.position + b.center, b.size));
            }

            u.alwaysLoaded = !u.hasBounds
                             || u.go.GetComponentInChildren<StreamAlwaysLoaded>(true) != null
                             || u.go.GetComponentInChildren<Camera>(true) != null
                             || u.go.GetComponentInChildren<StreamingSource>(true) != null
                             || u.go.GetComponentInChildren<StreamingWorld>(true) != null;
        }

        static void Add(Unit u, Bounds b)
        {
            if (!u.hasBounds) { u.bounds = b; u.hasBounds = true; }
            else u.bounds.Encapsulate(b);
        }

        public static Mesh MeshOf(Renderer r)
        {
            if (r is SkinnedMeshRenderer s) return s.sharedMesh;
            return r.TryGetComponent<MeshFilter>(out var f) ? f.sharedMesh : null;
        }

        public static Bounds TransformBounds(Matrix4x4 m, Bounds b)
        {
            Vector3 e = b.extents, x = m.MultiplyVector(new Vector3(e.x, 0, 0)),
                    y = m.MultiplyVector(new Vector3(0, e.y, 0)), z = m.MultiplyVector(new Vector3(0, 0, e.z));
            var size = new Vector3(Mathf.Abs(x.x) + Mathf.Abs(y.x) + Mathf.Abs(z.x),
                                   Mathf.Abs(x.y) + Mathf.Abs(y.y) + Mathf.Abs(z.y),
                                   Mathf.Abs(x.z) + Mathf.Abs(y.z) + Mathf.Abs(z.z)) * 2;
            return new Bounds(m.MultiplyPoint3x4(b.center), size);
        }
    }
}
