// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Stream.Editor
{
    /// <summary>Merge mode of the proxy baker: one submesh per material, 32-bit indices.</summary>
    internal sealed class MeshMerger
    {
        readonly SortedDictionary<string, (Material material, List<CombineInstance> parts)> _groups =
            new SortedDictionary<string, (Material, List<CombineInstance>)>(System.StringComparer.Ordinal);

        public Fnv64 signature = Fnv64.New();
        public int inputs;

        /// <summary>The renderers of a unit that a proxy represents: lowest LOD only, large enough, enabled.</summary>
        public void Add(GameObject unit, Transform cellRoot, float minSize, Vector3 pivot)
        {
            var skip = new HashSet<Renderer>();
            foreach (var group in unit.GetComponentsInChildren<LODGroup>(true))
            {
                var lods = group.GetLODs();
                if (lods.Length < 2) continue;
                var last = new HashSet<Renderer>(lods[lods.Length - 1].renderers.Where(r => r != null));
                foreach (var lod in lods.Take(lods.Length - 1))
                    foreach (var r in lod.renderers)
                        if (r != null && !last.Contains(r)) skip.Add(r);
            }
            foreach (var r in unit.GetComponentsInChildren<MeshRenderer>(true))
            {
                if (skip.Contains(r) || !r.enabled || !ActiveBelow(r.transform, cellRoot)) continue;
                if (!r.TryGetComponent<MeshFilter>(out var filter) || filter.sharedMesh == null) continue;
                var mesh = filter.sharedMesh;
                var bounds = ObjectCollector.TransformBounds(r.transform.localToWorldMatrix, mesh.bounds);
                if (Mathf.Max(bounds.size.x, Mathf.Max(bounds.size.y, bounds.size.z)) < minSize) continue;
                Add(mesh, Matrix4x4.Translate(-pivot) * r.transform.localToWorldMatrix, r.sharedMaterials);
            }
        }

        void Add(Mesh mesh, Matrix4x4 matrix, Material[] materials)
        {
            if (materials.Length == 0) return;
            inputs++;
            string meshId = Id(mesh);
            for (int sub = 0; sub < mesh.subMeshCount; sub++)
            {
                var material = materials[Mathf.Min(sub, materials.Length - 1)];
                if (material == null) continue;
                string id = Id(material);
                if (!_groups.TryGetValue(id, out var g)) _groups[id] = g = (material, new List<CombineInstance>());
                g.parts.Add(new CombineInstance { mesh = mesh, subMeshIndex = sub, transform = matrix });
                signature.Add(meshId);
                signature.Add(sub);
                signature.Add(id);
                for (int i = 0; i < 16; i++) signature.Add(matrix[i]);
            }
        }

        static bool ActiveBelow(Transform t, Transform root)
        {
            for (; t != null && t != root; t = t.parent)
                if (!t.gameObject.activeSelf) return false;
            return true;
        }

        static string Id(Object o) =>
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(o, out string guid, out long id) && !string.IsNullOrEmpty(guid)
                ? guid + ":" + id
                : o.name + ":" + (o is Mesh m ? m.vertexCount : 0);

        /// <summary>The merged mesh and its materials; null when nothing was added.</summary>
        public Mesh Build(out Material[] materials)
        {
            materials = _groups.Values.Select(g => g.material).ToArray();
            if (_groups.Count == 0) return null;
            var perMaterial = new List<Mesh>();
            foreach (var g in _groups.Values)
            {
                var m = new Mesh { indexFormat = IndexFormat.UInt32 };
                m.CombineMeshes(g.parts.ToArray(), true, true);
                perMaterial.Add(m);
            }
            var result = new Mesh { indexFormat = IndexFormat.UInt32 };
            result.CombineMeshes(perMaterial.Select(m => new CombineInstance { mesh = m, transform = Matrix4x4.identity }).ToArray(), false, false);
            result.RecalculateBounds();
            foreach (var m in perMaterial) Object.DestroyImmediate(m);
            return result;
        }
    }
}
