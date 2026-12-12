// Mesh -> cluster LOD DAG (docs/DESIGN.md section 1). The loop structure follows the design described by
// Karis et al. 2021 and meshoptimizer's demo/clusterlod.h (MIT); this is an independent C# implementation.
using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using Native = VirtualGeometry.EditorTools.MeshOptimizerNative;

namespace VirtualGeometry.EditorTools
{
    public static unsafe class VGMeshBuilder
    {
        /// <summary>Builds an in-memory asset (including its fallback mesh). Does not touch the AssetDatabase.</summary>
        public static VGMeshAsset Build(Mesh mesh, VGBuildSettings settings = null)
        {
            var asset = new Builder(mesh, settings ?? new VGBuildSettings()).Run();
            asset.fallbackMesh = VGMeshFile.CreateFallbackMesh(asset);
            asset.sourceMesh = mesh;
            return asset;
        }

        /// <summary>Builds, writes a .vgeo file, imports it if it is inside the project, and returns the asset path.</summary>
        public static string BuildToFile(Mesh mesh, string vgeoPath, VGBuildSettings s = null)
        {
            var asset = new Builder(mesh, s ?? new VGBuildSettings()).Run();
            asset.sourceMesh = mesh;
            string path = vgeoPath.Replace('\\', '/');
            string root = Path.GetFullPath(".").Replace('\\', '/') + "/";
            string full = Path.GetFullPath(path).Replace('\\', '/');
            if (full.StartsWith(root, StringComparison.Ordinal)) path = full.Substring(root.Length);
            string dir = Path.GetDirectoryName(full);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            VGMeshFile.Write(full, asset);
            UnityEngine.Object.DestroyImmediate(asset);
            if (path.StartsWith("Assets/", StringComparison.Ordinal) || path.StartsWith("Packages/", StringComparison.Ordinal))
                AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            return path;
        }

        sealed class Cluster
        {
            public int[] indices;          // global vertex indices, 3 per triangle
            public int level;
            public Vector4 lodSphere, parentSphere;
            public float lodError, parentError = VGConstants.InfiniteError;
            public uint group = VGConstants.InvalidIndex;
            public int slot;
        }

        sealed class GroupResult
        {
            public List<int[]> clusters;
            public Vector4 sphere;
            public float error;
            public int level;
        }

        sealed class Builder
        {
            readonly VGBuildSettings settings;
            readonly string name;
            readonly int slotCount;
            readonly List<int>[] slotIndices;
            Vector3[] positions, normals;
            Vector2[] uvs;
            Vector4[] tangents;            // xyz unit, w bitangent sign; zero = none
            uint[] positionId;             // vertex -> first vertex with the same position
            bool[] submeshBorder;          // by position id: shared by several submeshes, never moved
            bool[] uvSeam;                 // by position id: vertices there have different UVs (a UV island border)
            int sourceTriangles;
            uint groupCount;

            public Builder(Mesh mesh, VGBuildSettings s)
            {
                if (mesh == null) throw new ArgumentNullException(nameof(mesh));
                settings = s;
                name = mesh.name;
                slotCount = mesh.subMeshCount;
                if (slotCount > 255) throw new ArgumentException($"{name}: more than 255 submeshes");
                slotIndices = new List<int>[slotCount];
                Load(mesh);
            }

            // Reads the mesh, merges identical vertices and drops degenerate triangles.
            void Load(Mesh mesh)
            {
                using var dataArray = MeshUtility.AcquireReadOnlyMeshData(mesh);
                var data = dataArray[0];
                int n = data.vertexCount;
                using var p = new NativeArray<Vector3>(n, Allocator.TempJob);
                using var nr = new NativeArray<Vector3>(n, Allocator.TempJob);
                using var uv = new NativeArray<Vector2>(n, Allocator.TempJob);
                using var tg = new NativeArray<Vector4>(n, Allocator.TempJob);
                data.GetVertices(p);
                bool hasNormals = data.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.Normal);
                if (hasNormals) data.GetNormals(nr);
                hasUVs = data.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.TexCoord0);
                if (hasUVs) data.GetUVs(0, uv);
                bool hasTangents = settings.tangents && hasUVs && data.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.Tangent);
                if (hasTangents) data.GetTangents(tg);

                var map = new Dictionary<VertexKey, int>(n, new ExactComparer());
                var remap = new int[n];
                var vp = new List<Vector3>(n);
                var vn = new List<Vector3>(n);
                var vt = new List<Vector2>(n);
                var vg = new List<Vector4>(n);
                for (int i = 0; i < n; i++)
                {
                    // + 0f turns -0 into +0 so both weld.
                    var key = new VertexKey { p = p[i] + Vector3.zero, n = nr[i] + Vector3.zero, uv = uv[i] + Vector2.zero, t = tg[i] + Vector4.zero };
                    if (!map.TryGetValue(key, out int v))
                    {
                        v = vp.Count;
                        map.Add(key, v);
                        vp.Add(key.p); vn.Add(key.n); vt.Add(key.uv); vg.Add(key.t);
                    }
                    remap[i] = v;
                }
                positions = vp.ToArray(); normals = vn.ToArray(); uvs = vt.ToArray(); tangents = vg.ToArray();

                positionId = new uint[positions.Length];
                fixed (uint* dst = positionId)
                fixed (Vector3* src = positions)
                    Native.meshopt_generatePositionRemap(dst, (float*)src, (nuint)positions.Length, 12);

                var owner = new int[positions.Length]; // 0 = unused, s+1 = one submesh, -1 = several
                for (int s = 0; s < slotCount; s++)
                {
                    var list = slotIndices[s] = new List<int>();
                    var sub = data.GetSubMesh(s);
                    if (sub.topology != MeshTopology.Triangles)
                    {
                        Debug.LogWarning($"VirtualGeometry: {name} submesh {s} is not a triangle list; skipped.");
                        continue;
                    }
                    using var idx = new NativeArray<int>(sub.indexCount, Allocator.TempJob);
                    data.GetIndices(idx, s);
                    for (int i = 0; i + 2 < idx.Length; i += 3)
                    {
                        int a = remap[idx[i]], b = remap[idx[i + 1]], c = remap[idx[i + 2]];
                        if (IsDegenerate(positions[a], positions[b], positions[c])) continue;
                        list.Add(a); list.Add(b); list.Add(c);
                        for (int k = 0; k < 3; k++)
                        {
                            uint id = positionId[k == 0 ? a : k == 1 ? b : c];
                            if (owner[id] == 0) owner[id] = s + 1;
                            else if (owner[id] != s + 1) owner[id] = -1;
                        }
                    }
                    sourceTriangles += list.Count / 3;
                }
                if (sourceTriangles == 0) throw new ArgumentException($"{name}: no non-degenerate triangles");
                submeshBorder = new bool[positions.Length];
                for (int i = 0; i < owner.Length; i++) submeshBorder[i] = owner[i] < 0;

                // UV island borders: a position whose vertices carry different UVs. The seam-crossing retry keeps them.
                uvSeam = new bool[positions.Length];
                for (int i = 0; i < positions.Length; i++)
                {
                    uint id = positionId[i];
                    if (id != i && !uvs[i].Equals(uvs[id])) uvSeam[id] = true;
                }

                if (!hasNormals) ComputeNormals();
                if (settings.tangents && hasUVs && !hasTangents) GenerateTangents();
                for (int i = 0; i < tangents.Length; i++)
                {
                    // Unity meshes may hold zero or non-unit tangents; keep only usable ones (the resolve derives the rest).
                    Vector3 t = tangents[i];
                    float len = t.magnitude;
                    tangents[i] = len > 1e-6f && !float.IsNaN(len) ? new Vector4(t.x / len, t.y / len, t.z / len, tangents[i].w < 0f ? -1f : 1f) : Vector4.zero;
                }
            }

            bool hasUVs;

            // MikkTSpace-like tangents from meshoptimizer for meshes without their own: per corner, averaged per vertex
            // (a welded vertex shares position, normal and UV, so its corners agree but for mirrored-UV edge cases).
            void GenerateTangents()
            {
                int total = 0;
                foreach (var list in slotIndices) total += list.Count;
                var indices = new uint[total];
                int o = 0;
                foreach (var list in slotIndices) foreach (int v in list) indices[o++] = (uint)v;
                var corner = new float[total * 4];
                fixed (float* dst = corner)
                fixed (uint* idx = indices)
                fixed (Vector3* pp = positions, nn = normals)
                fixed (Vector2* tt = uvs)
                    Native.meshopt_generateTangents(dst, idx, (nuint)total, (float*)pp, (nuint)positions.Length, 12,
                        (float*)nn, 12, (float*)tt, 8, 0);
                var sum = new Vector4[positions.Length];
                for (int i = 0; i < total; i++)
                    sum[indices[i]] += new Vector4(corner[i * 4], corner[i * 4 + 1], corner[i * 4 + 2], corner[i * 4 + 3]);
                for (int i = 0; i < sum.Length; i++) tangents[i] = sum[i];
            }

            void ComputeNormals()
            {
                var sum = new Vector3[positions.Length];
                foreach (var list in slotIndices)
                    for (int i = 0; i < list.Count; i += 3)
                    {
                        Vector3 a = positions[list[i]];
                        Vector3 face = Vector3.Cross(positions[list[i + 1]] - a, positions[list[i + 2]] - a);
                        for (int k = 0; k < 3; k++) sum[positionId[list[i + k]]] += face;
                    }
                for (int i = 0; i < normals.Length; i++) normals[i] = sum[positionId[i]].normalized;
            }

            public VGMeshAsset Run()
            {
                var all = new List<Cluster>();
                for (int s = 0; s < slotCount; s++)
                    if (slotIndices[s].Count > 0) BuildDag(s, all);
                var asset = Encode(all);
                asset.SortClustersForCulling();
                WarnIfStuckOnUvSeams(asset);
                return asset;
            }

            // A textured mesh whose faces are separate UV islands (per-face UV exports) cannot simplify while its UV seams
            // are protected: the DAG stops at LOD 0 and every far instance draws all of its leaf clusters. Say so once.
            void WarnIfStuckOnUvSeams(VGMeshAsset asset)
            {
                if (asset.lodLevelCount > 1 || !settings.simplifyAcrossSeams || settings.collapseUvSeams) return;
                int roots = 0;
                foreach (var c in asset.clusters) if (c.parentLodError >= VGConstants.InfiniteError) roots++;
                if (roots <= slotCount || Array.IndexOf(uvSeam, true) < 0) return;
                Debug.LogWarning($"VirtualGeometry: {name} did not simplify past LOD 0 ({roots} root clusters): its UV seams are " +
                    "protected and they cut every group (faces mapped as separate UV islands). Far instances draw every leaf " +
                    "cluster. VGBuildSettings.collapseUvSeams builds coarser levels at the price of textures smeared across islands.");
            }

            void BuildDag(int slot, List<Cluster> all)
            {
                var pool = new List<Cluster>();
                foreach (var tris in Clusterize(slotIndices[slot].ToArray()))
                    pool.Add(new Cluster { indices = tris, slot = slot });
                Parallel.For(0, pool.Count, i => pool[i].parentSphere = pool[i].lodSphere = BoundingSphere(pool[i].indices));
                all.AddRange(pool);

                var shared = new int[positions.Length]; // by position id: 0 = unseen, g+1 = one group, -1 = several
                int groupSize = Mathf.Max(2, settings.groupSize);
                // Past the single root, keep halving it (a group of one with no shared border) while it has more than
                // rootMinTriangles: a far instance then draws a few triangles instead of a full cluster.
                bool MoreToDo() => pool.Count > 1 || (pool.Count == 1 && settings.rootMinTriangles > 0
                                                      && pool[0].indices.Length / 3 > settings.rootMinTriangles);
                while (MoreToDo())
                {
                    var groups = Partition(pool, groupSize);
                    Array.Clear(shared, 0, shared.Length);
                    if (settings.lockBorders)
                        for (int g = 0; g < groups.Count; g++)
                            foreach (var c in groups[g])
                                foreach (int v in c.indices)
                                {
                                    uint id = positionId[v];
                                    if (shared[id] == 0) shared[id] = g + 1;
                                    else if (shared[id] != g + 1) shared[id] = -1;
                                }

                    var results = new GroupResult[groups.Count];
                    Parallel.For(0, groups.Count, g => results[g] = SimplifyGroup(groups[g], shared));

                    var next = new List<Cluster>(pool.Count);
                    bool progressed = false;
                    for (int g = 0; g < groups.Count; g++)
                    {
                        var r = results[g];
                        if (r == null) { next.AddRange(groups[g]); continue; }
                        progressed = true;
                        uint id = groupCount++;
                        foreach (var child in groups[g]) { child.parentSphere = r.sphere; child.parentError = r.error; }
                        foreach (var tris in r.clusters)
                        {
                            var c = new Cluster
                            {
                                indices = tris, slot = slot, level = r.level, group = id,
                                lodSphere = r.sphere, parentSphere = r.sphere, lodError = r.error,
                            };
                            next.Add(c);
                            all.Add(c);
                        }
                    }
                    if (!progressed)
                    {
                        // Bigger groups have fewer locked edges; give up once everything is already one group.
                        if (groups.Count == 1) break;
                        groupSize *= 2;
                    }
                    pool = next;
                }
            }

            List<List<Cluster>> Partition(List<Cluster> pool, int groupSize)
            {
                var groups = new List<List<Cluster>>();
                if (pool.Count <= groupSize) { groups.Add(pool); return groups; }

                int total = 0;
                foreach (var c in pool) total += c.indices.Length;
                var indices = new uint[total];
                var counts = new uint[pool.Count];
                for (int i = 0, o = 0; i < pool.Count; i++)
                {
                    counts[i] = (uint)pool[i].indices.Length;
                    foreach (int v in pool[i].indices) indices[o++] = positionId[v];
                }
                var part = new uint[pool.Count];
                int partCount;
                fixed (uint* dst = part, idx = indices, cnt = counts)
                fixed (Vector3* pos = positions)
                    partCount = (int)Native.meshopt_partitionClusters(dst, idx, (nuint)total, cnt, (nuint)pool.Count,
                        (float*)pos, (nuint)positions.Length, 12, (nuint)groupSize);
                for (int i = 0; i < partCount; i++) groups.Add(new List<Cluster>());
                for (int i = 0; i < pool.Count; i++) groups[(int)part[i]].Add(pool[i]);
                groups.RemoveAll(g => g.Count == 0);
                return groups;
            }

            // Merge, simplify with the group border locked, re-split. Returns null if the group is stuck.
            GroupResult SimplifyGroup(List<Cluster> group, int[] shared)
            {
                var local = new Dictionary<int, int>(group.Count * 128);
                var global = new List<int>(group.Count * 128);
                int total = 0;
                foreach (var c in group) total += c.indices.Length;
                var indices = new uint[total];
                int o = 0;
                foreach (var c in group)
                    foreach (int v in c.indices)
                    {
                        if (!local.TryGetValue(v, out int l)) { l = global.Count; local.Add(v, l); global.Add(v); }
                        indices[o++] = (uint)l;
                    }

                int n = global.Count;
                int attributeCount = settings.uvWeight > 0f ? 5 : 3;
                var pos = new Vector3[n];
                var attributes = new float[n * attributeCount];
                var locks = new byte[n];
                for (int i = 0; i < n; i++)
                {
                    int v = global[i];
                    pos[i] = positions[v];
                    attributes[i * attributeCount] = normals[v].x;
                    attributes[i * attributeCount + 1] = normals[v].y;
                    attributes[i * attributeCount + 2] = normals[v].z;
                    if (attributeCount == 5) { attributes[i * 5 + 3] = uvs[v].x; attributes[i * 5 + 4] = uvs[v].y; }
                    uint id = positionId[v];
                    if (submeshBorder[id] || shared[id] < 0) locks[i] = Native.SimplifyVertexLock;
                }
                var weights = new float[] { settings.normalWeight, settings.normalWeight, settings.normalWeight, settings.uvWeight, settings.uvWeight };
                // The seam-crossing retry keeps UV island borders (Protect): only normal seams may collapse.
                var protect = new byte[n];
                for (int i = 0; i < n; i++)
                    protect[i] = (byte)(locks[i] | (uvSeam[positionId[global[i]]] ? Native.SimplifyVertexProtect : 0));
                bool masked = settings.IsMasked(group[0].slot);

                int triangles = total / 3;
                int target = Mathf.Max(1, (int)(triangles * settings.simplifyRatio));
                // Aim for whole clusters so that re-splitting does not leave fragments.
                if (target > VGConstants.MaxClusterTriangles) target -= target % VGConstants.MaxClusterTriangles;
                var result = new uint[total];
                float error = 0f;
                int Simplify(uint options, byte[] vertexFlags)
                {
                    float e = 0f;
                    int c;
                    fixed (uint* dst = result, src = indices)
                    fixed (Vector3* pp = pos)
                    fixed (float* a = attributes, w = weights)
                    fixed (byte* lk = vertexFlags)
                        c = (int)Native.meshopt_simplifyWithAttributes(dst, src, (nuint)total, (float*)pp, (nuint)n, 12,
                            a, (nuint)(attributeCount * 4), w, (nuint)attributeCount, lk, (nuint)(target * 3), float.MaxValue,
                            options, &e);
                    error = e;
                    return c;
                }
                bool Stuck(int c) => c == 0 || c / 3 > triangles * settings.stuckRatio;
                // Pruning towards an unlimited error ignores vertex locks: it may delete a part that touches the group
                // border, opening a crack against the neighbouring group. Such a result is redone without pruning.
                int lockedCount = 0;
                foreach (byte l in locks) if (l != 0) lockedCount++;
                bool KeepsBorder(int c)
                {
                    if (lockedCount == 0) return true;
                    var seen = new bool[n];
                    int found = 0;
                    for (int i = 0; i < c; i++)
                    {
                        uint v = result[i];
                        if (locks[v] != 0 && !seen[v]) { seen[v] = true; found++; }
                    }
                    return found == lockedCount;
                }
                int Retry(uint options, byte[] flags)
                {
                    int c = Simplify(options, flags);
                    if ((options & Native.SimplifyPrune) != 0 && c > 0 && !KeepsBorder(c)) c = Simplify(options & ~Native.SimplifyPrune, flags);
                    return c;
                }
                // Masked slots: open borders stay (a leaf card is all border and would otherwise collapse into a sliver,
                // the far-foliage speckles) and nothing is pruned, so coarse levels keep LOD 0's alpha-tested coverage.
                uint strict = Native.SimplifyErrorAbsolute | (masked ? Native.SimplifyLockBorder : 0u);
                int count = Simplify(strict, locks);
                // Seams everywhere (split normals or UVs) lock every edge. Group borders stay locked either way. The retry
                // collapses across normal seams only; UV seams keep their topology, so per-triangle UVs (and with them the
                // trim-sheet or atlas region each face maps) survive.
                uint permissive = strict | Native.SimplifyPermissive | (masked ? 0u : Native.SimplifyPrune);
                if (Stuck(count) && settings.simplifyAcrossSeams)
                    count = Retry(permissive, protect);
                if (Stuck(count) && settings.simplifyAcrossSeams && settings.collapseUvSeams)
                    count = Retry(permissive, locks);
                if (Stuck(count)) return null;

                var r = new GroupResult { error = error };
                foreach (var c in group)
                {
                    r.error = Mathf.Max(r.error, c.lodError);
                    r.level = Mathf.Max(r.level, c.level + 1);
                }
                r.sphere = Enclose(group);

                Array.Resize(ref result, count);
                var resultGlobal = new int[count];
                for (int i = 0; i < count; i++) resultGlobal[i] = global[(int)result[i]];
                r.clusters = Clusterize(resultGlobal);
                return r;
            }

            // Splits a triangle list (global vertex indices) into clusters of <= 128 triangles / vertices.
            List<int[]> Clusterize(int[] source)
            {
                var local = new Dictionary<int, int>(source.Length / 3);
                var global = new List<int>(source.Length / 3);
                var indices = new uint[source.Length];
                for (int i = 0; i < source.Length; i++)
                {
                    int v = source[i];
                    if (!local.TryGetValue(v, out int l)) { l = global.Count; local.Add(v, l); global.Add(v); }
                    indices[i] = (uint)l;
                }
                var pos = new Vector3[global.Count];
                for (int i = 0; i < pos.Length; i++) pos[i] = positions[global[i]];

                const int maxV = VGConstants.MaxClusterVertices, maxT = VGConstants.MaxClusterTriangles;
                int minT = Mathf.Clamp(settings.minClusterTriangles, 1, maxT);
                int bound = (int)Native.meshopt_buildMeshletsBound((nuint)indices.Length, maxV, (nuint)minT);
                var meshlets = new Native.Meshlet[bound];
                var meshletVertices = new uint[indices.Length];
                var meshletTriangles = new byte[indices.Length];
                int count;
                fixed (Native.Meshlet* m = meshlets)
                fixed (uint* mv = meshletVertices, idx = indices)
                fixed (byte* mt = meshletTriangles)
                fixed (Vector3* pp = pos)
                    count = (int)Native.meshopt_buildMeshletsSpatial(m, mv, mt, idx, (nuint)indices.Length, (float*)pp,
                        (nuint)pos.Length, 12, maxV, (nuint)minT, maxT, settings.fillWeight);

                var clusters = new List<int[]>(count);
                for (int i = 0; i < count; i++)
                {
                    var m = meshlets[i];
                    var tris = new int[m.triangleCount * 3];
                    for (int t = 0; t < tris.Length; t++)
                        tris[t] = global[(int)meshletVertices[m.vertexOffset + meshletTriangles[m.triangleOffset + t]]];
                    clusters.Add(tris);
                }
                return clusters;
            }

            Vector4 BoundingSphere(int[] indices)
            {
                Aabb(indices, out Vector3 min, out Vector3 max);
                Vector3 c = (min + max) * 0.5f;
                float r = 0f;
                foreach (int v in indices) r = Mathf.Max(r, Vector3.Distance(c, positions[v]));
                return new Vector4(c.x, c.y, c.z, r * 1.00001f);
            }

            void Aabb(int[] indices, out Vector3 min, out Vector3 max)
            {
                min = Vector3.positiveInfinity; max = Vector3.negativeInfinity;
                foreach (int v in indices) { min = Vector3.Min(min, positions[v]); max = Vector3.Max(max, positions[v]); }
            }

            static Vector4 Enclose(List<Cluster> group)
            {
                var spheres = new Vector4[group.Count];
                for (int i = 0; i < spheres.Length; i++) spheres[i] = group[i].lodSphere;
                Native.Bounds b;
                fixed (Vector4* s = spheres)
                    b = Native.meshopt_computeSphereBounds((float*)s, (nuint)spheres.Length, 16, (float*)s + 3, 16);
                var c = new Vector3(b.centerX, b.centerY, b.centerZ);
                float r = 0f;
                foreach (var s in spheres) r = Mathf.Max(r, Vector3.Distance(c, s) + s.w);
                return new Vector4(c.x, c.y, c.z, r * 1.00001f);
            }

            VGMeshAsset Encode(List<Cluster> all)
            {
                var clusters = new VGCluster[all.Count];
                var vertices = new List<VGVertex>(sourceTriangles * 2);
                var triangles = new List<uint>(sourceTriangles * 2);
                var local = new Dictionary<int, int>(256);
                Vector3 meshMin = Vector3.positiveInfinity, meshMax = Vector3.negativeInfinity;
                int levels = 1;
                for (int i = 0; i < all.Count; i++)
                {
                    var c = all[i];
                    int vertexOffset = vertices.Count, triangleOffset = triangles.Count;
                    local.Clear();
                    int Local(int v)
                    {
                        if (local.TryGetValue(v, out int l)) return l;
                        l = local.Count;
                        local.Add(v, l);
                        var vertex = new VGVertex { position = positions[v], normalOct = VGPacking.EncodeOctNormal(normals[v]), uv = uvs[v] };
                        vertex.Tangent = tangents[v];
                        vertices.Add(vertex);
                        return l;
                    }
                    for (int t = 0; t < c.indices.Length; t += 3)
                    {
                        int a = Local(c.indices[t]), b = Local(c.indices[t + 1]), d = Local(c.indices[t + 2]);
                        triangles.Add(VGPacking.PackTriangle(a, b, d));
                    }
                    Aabb(c.indices, out Vector3 min, out Vector3 max);
                    meshMin = Vector3.Min(meshMin, min); meshMax = Vector3.Max(meshMax, max); // every level: coarser clusters may bulge past LOD 0, and instance culling relies on bounds enclosing them
                    levels = Mathf.Max(levels, c.level + 1);
                    clusters[i] = new VGCluster
                    {
                        boundsCenter = (min + max) * 0.5f, boundsExtents = (max - min) * 0.5f,
                        vertexOffset = (uint)vertexOffset, triangleOffset = (uint)triangleOffset,
                        lodSphere = c.lodSphere, parentLodSphere = c.parentSphere,
                        lodError = c.lodError, parentLodError = c.parentError,
                        counts = VGCluster.PackCounts(local.Count, c.indices.Length / 3),
                        info = VGCluster.PackInfo(c.level, c.slot),
                        groupIndex = c.group,
                    };
                }

                var asset = ScriptableObject.CreateInstance<VGMeshAsset>();
                asset.name = name;
                var bounds = new UnityEngine.Bounds();
                bounds.SetMinMax(meshMin, meshMax);
                asset.bounds = bounds;
                asset.lodLevelCount = levels;
                asset.materialSlotCount = slotCount;
                asset.clusters = clusters;
                asset.vertices = vertices.ToArray();
                asset.triangles = triangles.ToArray();
                asset.SourceTriangleCount = sourceTriangles;
                return asset;
            }
        }

        static bool IsDegenerate(Vector3 a, Vector3 b, Vector3 c)
        {
            if (a.Equals(b) || b.Equals(c) || a.Equals(c)) return true;
            // double precision: tiny but real triangles must survive
            double ux = (double)b.x - a.x, uy = (double)b.y - a.y, uz = (double)b.z - a.z;
            double vx = (double)c.x - a.x, vy = (double)c.y - a.y, vz = (double)c.z - a.z;
            return uy * vz - uz * vy == 0.0 && uz * vx - ux * vz == 0.0 && ux * vy - uy * vx == 0.0;
        }

        struct VertexKey { public Vector3 p, n; public Vector2 uv; public Vector4 t; }

        // Bit-exact comparison (Vector3 == is approximate).
        sealed class ExactComparer : IEqualityComparer<VertexKey>
        {
            public bool Equals(VertexKey a, VertexKey b) => a.p.Equals(b.p) && a.n.Equals(b.n) && a.uv.Equals(b.uv) && a.t.Equals(b.t);

            public int GetHashCode(VertexKey k) =>
                HashCode.Combine(HashCode.Combine(k.p.x, k.p.y, k.p.z, k.n.x, k.n.y, k.n.z, k.uv.x, k.uv.y), k.t.x, k.t.w);
        }
    }
}
