// Batch-mode acceptance checks: -executeMethod VirtualGeometry.EditorTools.VGBuilderValidation.Run
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGBuilderValidation
    {
        const string TempFolder = "Assets/VGSamples/Builder/ValidationTemp";
        static int s_Failures;
        /// <summary>Skips the LOD-cut check of the 1M-triangle mesh (about 20 minutes of crack hashing). Small meshes keep theirs.</summary>
        public static bool SkipLargeCuts;

        public static void Run()
        {
            s_Failures = 0;
            try
            {
                ConfigurePlugins();
                LargeMesh();
                SmallMeshes();
                MaterialMeshes();
            }
            catch (Exception e) { Check(false, "exception: " + e); }
            finally { AssetDatabase.DeleteAsset(TempFolder); }
            Debug.Log($"VG-{(s_Failures == 0 ? "PASS" : "FAIL")} summary: {s_Failures} failure(s)");
            VGValidationExit.Exit("VGBuilderValidation", s_Failures == 0 ? 0 : 1, true);
        }

        static void Check(bool ok, string message)
        {
            if (!ok) s_Failures++;
            Debug.Log($"VG-{(ok ? "PASS" : "FAIL")} {message}");
        }

        // The native libraries are Editor-only.
        static void ConfigurePlugins()
        {
            const string root = "Packages/com.twest.virtualgeometry/Editor/Plugins/";
            foreach (var (path, os) in new[] { (root + "Linux/x86_64/libvgmeshopt.so", "Linux"), (root + "Windows/x86_64/vgmeshopt.dll", "Windows") })
            {
                if (AssetImporter.GetAtPath(path) is not PluginImporter p) continue;
                bool ok = !p.GetCompatibleWithAnyPlatform() && p.GetCompatibleWithEditor() && p.GetEditorData("OS") == os;
                if (!ok)
                {
                    p.SetCompatibleWithAnyPlatform(false);
                    p.SetCompatibleWithEditor(true);
                    p.SetEditorData("OS", os);
                    p.SetEditorData("CPU", "x86_64");
                    p.SaveAndReimport();
                }
                Check(p.GetCompatibleWithEditor() && !p.GetCompatibleWithAnyPlatform(), $"plugin {os} is Editor-only");
            }
        }

        static void LargeMesh()
        {
            var mesh = DisplacedSphere(290);
            int sourceTriangles = (int)(mesh.GetIndexCount(0) / 3);
            var watch = Stopwatch.StartNew();
            var asset = VGMeshBuilder.Build(mesh);
            double seconds = watch.Elapsed.TotalSeconds;
            string error = asset.Validate();
            Check(sourceTriangles >= 1_000_000 && seconds < 60 && error == null,
                $"[1] {sourceTriangles} triangles built in {seconds:F1} s; Validate: {error ?? "ok"}");
            Dag(asset, sourceTriangles, "[2]");
            if (SkipLargeCuts) Debug.Log("VG-INFO [3] large-mesh cuts skipped (quick mode)");
            else Cuts(asset, "[3]", true);
            Debug.Log($"fallback mesh: {asset.fallbackMesh.triangles.Length / 3} triangles ({100f * (asset.fallbackMesh.triangles.Length / 3) / sourceTriangles:F2}%)");

            Directory.CreateDirectory(TempFolder);
            AssetDatabase.Refresh();
            string a = VGMeshBuilder.BuildToFile(mesh, TempFolder + "/a.vgeo");
            string b = VGMeshBuilder.BuildToFile(mesh, TempFolder + "/b.vgeo");
            byte[] x = File.ReadAllBytes(a), y = File.ReadAllBytes(b);
            Check(x.AsSpan().SequenceEqual(y), $"[4] two builds give identical .vgeo files ({x.Length} / {y.Length} bytes)");

            var imported = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(a);
            Check(imported != null && imported.Validate() == null && imported.fallbackMesh != null
                  && imported.clusters.Length == asset.clusters.Length && imported.triangles.Length == asset.triangles.Length,
                "importer: .vgeo loads as VGMeshAsset with fallback mesh");
        }

        static void SmallMeshes()
        {
            Primitive(PrimitiveType.Cube);
            Primitive(PrimitiveType.Sphere);

            // Closed sphere split into two submeshes: no cracks along the material border.
            var two = DisplacedSphere(48);
            var indices = two.GetTriangles(0);
            var v = two.vertices;
            var top = new List<int>();
            var bottom = new List<int>();
            for (int i = 0; i < indices.Length; i += 3)
            {
                var list = v[indices[i]].y + v[indices[i + 1]].y + v[indices[i + 2]].y > 0 ? top : bottom;
                list.Add(indices[i]); list.Add(indices[i + 1]); list.Add(indices[i + 2]);
            }
            two.subMeshCount = 2;
            two.SetTriangles(top, 0);
            two.SetTriangles(bottom, 1);
            Small(two, "2 submeshes", true, true);

            Small(OpenGrid(128), "open borders", true, false);

            // A project asset goes through the importer and keeps its source reference.
            Directory.CreateDirectory(TempFolder);
            AssetDatabase.Refresh();
            var grid = OpenGrid(32);
            AssetDatabase.CreateAsset(grid, TempFolder + "/grid.asset");
            var built = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(VGMeshBuilder.BuildToFile(grid, TempFolder + "/grid.vgeo"));
            Check(built != null && built.sourceMesh == grid, "importer: sourceMesh reference restored");
        }

        // ---------------------------------------------------------------- materials

        /// <summary>Triangles (over every cluster of every LOD level) whose three corners lie in different UV islands.</summary>
        public static int SmearedTriangles(VGMeshAsset a, VGMaterialTestMeshes.Atlas atlas, out int total)
        {
            int bad = 0;
            total = 0;
            foreach (var c in a.clusters)
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(a.triangles[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    int x = atlas.Island(a.vertices[c.vertexOffset + i0].uv), y = atlas.Island(a.vertices[c.vertexOffset + i1].uv),
                        z = atlas.Island(a.vertices[c.vertexOffset + i2].uv);
                    if (x != y || y != z) bad++;
                    total++;
                }
            return bad;
        }

        static void MaterialMeshes()
        {
            // [6] Trim-sheet pyramid, two materials: per-triangle UV island and material slot survive every LOD level.
            var pyramid = VGMaterialTestMeshes.TrimPyramid(5, 4, out var atlas);
            var asset = VGMeshBuilder.Build(pyramid);
            int smeared = SmearedTriangles(asset, atlas, out int total);
            int wrongSlot = 0, levelTriangles = 0, slivers = 0;
            foreach (var c in asset.clusters)
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(asset.triangles[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    Vector3 p0 = asset.vertices[c.vertexOffset + i0].position, p1 = asset.vertices[c.vertexOffset + i1].position,
                        p2 = asset.vertices[c.vertexOffset + i2].position;
                    Vector3 cross = Vector3.Cross(p1 - p0, p2 - p0);
                    float edge = Mathf.Max((p1 - p0).sqrMagnitude, (p2 - p1).sqrMagnitude, (p0 - p2).sqrMagnitude);
                    if (c.LodLevel > 0) levelTriangles++;
                    // A zero-area sliver (three collinear locked border vertices) has no meaningful normal: counted apart.
                    if (cross.magnitude < 1e-3f * edge) { slivers++; continue; }
                    Vector3 n = cross.normalized;
                    // Slot 1 (moss) is every horizontal face, facing up; slot 0 (stone) every riser. A flipped tread fails too.
                    bool wrong = c.MaterialSlot == 1 ? n.y < 0.7f : Mathf.Abs(n.y) > 0.7f; // faces bulge by 0.06: never exactly planar
                    if (wrong) wrongSlot++;
                }
            Check(asset.Validate() == null && smeared == 0 && wrongSlot == 0 && asset.lodLevelCount >= 3 && asset.materialSlotCount == 2,
                $"[6] trim pyramid, 2 materials: {asset.SourceTriangleCount} tris, {asset.lodLevelCount} levels, {total} tris over all levels " +
                $"({levelTriangles} coarser than LOD 0): {smeared} span two UV islands, {wrongSlot} carry the wrong material slot or face the wrong way ({slivers} zero-area slivers not classified)");
            Cuts(asset, "[6] trim pyramid", false);

            // [6b] Per-face UVs (every vertex a UV seam): the default build never stretches a triangle over two islands;
            // the old seam crossing (collapseUvSeams) does: the showcase pyramid's smear, kept as the control.
            var grid = VGMaterialTestMeshes.PerFaceUvGrid(24, out var gridAtlas);
            var fixedGrid = VGMeshBuilder.Build(grid);
            var oldGrid = VGMeshBuilder.Build(grid, new VGBuildSettings { collapseUvSeams = true });
            int fixedBad = SmearedTriangles(fixedGrid, gridAtlas, out int fixedTotal), oldBad = SmearedTriangles(oldGrid, gridAtlas, out int oldTotal);
            Check(fixedBad == 0 && oldBad > 0 && fixedGrid.Validate() == null,
                $"[6b] per-face UVs: default {fixedBad}/{fixedTotal} tris span two islands ({fixedGrid.lodLevelCount} levels); " +
                $"old seam crossing {oldBad}/{oldTotal} ({oldGrid.lodLevelCount} levels, the control)");

            // [7] Faceted (normals split at every vertex, UVs continuous): the seam-crossing retry still builds levels.
            var faceted = Faceted(DisplacedSphere(32));
            var facetedAsset = VGMeshBuilder.Build(faceted);
            Check(facetedAsset.Validate() == null && facetedAsset.lodLevelCount >= 4,
                $"[7] faceted sphere, continuous UVs: {facetedAsset.SourceTriangleCount} tris -> {facetedAsset.lodLevelCount} levels");
            Cuts(facetedAsset, "[7] faceted sphere", true);

            // [8] Tangents: generated (meshoptimizer) for a mesh without them, copied from one with them; Unity's convention
            // bitangent = cross(n, t) * w along +V.
            var open = OpenGrid(32);
            var generated = VGMeshBuilder.Build(open);
            open.RecalculateTangents();
            var source = VGMeshBuilder.Build(open);
            var byPosition = new Dictionary<Vector3, Vector4>();
            var srcPositions = open.vertices;
            var srcTangents = open.tangents;
            for (int i = 0; i < srcPositions.Length; i++) byPosition[srcPositions[i]] = srcTangents[i];
            int noTangent = 0, wrongGenerated = 0, wrongCopied = 0;
            foreach (var v in generated.vertices)
            {
                if (!v.HasTangent) { noTangent++; continue; }
                Vector4 t = v.Tangent;
                Vector3 n = VGPacking.DecodeOctNormal(v.normalOct);
                Vector3 bitangent = Vector3.Cross(n, t) * t.w;
                if (((Vector3)t).x < 0.8f || bitangent.z < 0.8f) wrongGenerated++; // OpenGrid: U along +X, V along +Z (slopes up to 0.4)
            }
            foreach (var v in source.vertices)
            {
                if (!v.HasTangent || !byPosition.TryGetValue(v.position, out var want)) { noTangent++; continue; }
                Vector4 t = v.Tangent;
                if (Vector3.Dot(t, want) < 0.999f || Mathf.Sign(t.w) != Mathf.Sign(want.w)) wrongCopied++;
            }
            Check(noTangent == 0 && wrongGenerated == 0 && wrongCopied == 0,
                $"[8] tangents: {generated.vertices.Length} generated, {wrongGenerated} wrong; {source.vertices.Length} copied from the mesh, {wrongCopied} wrong; {noTangent} missing");

            // [9] Masked cards: coarse levels keep LOD 0's coverage (every card, full area); an opaque build shrinks them.
            var cards = VGMaterialTestMeshes.CrossedCards(600, 12f, 0.35f, 7);
            var masked = VGMeshBuilder.Build(cards, new VGBuildSettings { masked = true });
            var opaque = VGMeshBuilder.Build(cards);
            double lod0 = Measure(masked, c => c.LodLevel == 0, out int lod0Tris, out _);
            double maskedRoots = Measure(masked, c => c.parentLodError >= VGConstants.InfiniteError, out int maskedRootTris, out _);
            double opaqueRoots = Measure(opaque, c => c.parentLodError >= VGConstants.InfiniteError, out int opaqueRootTris, out _);
            bool maskedCutsOk = CutsOk(masked, false, out string maskedCuts);
            Check(masked.Validate() == null && Math.Abs(maskedRoots - lod0) / lod0 < 1e-3 && maskedCutsOk,
                $"[9] masked cards: LOD 0 {lod0Tris} tris; coarsest cut {maskedRootTris} tris, area {100 * maskedRoots / lod0:F2}% of LOD 0 " +
                $"(opaque build: {opaqueRootTris} tris, {100 * opaqueRoots / lod0:F1}%); cuts {maskedCuts}");
        }

        // Every triangle with its own three vertices and the face normal (flat shading); UVs planar, so continuous.
        static Mesh Faceted(Mesh smooth)
        {
            var v = smooth.vertices;
            var t = smooth.triangles;
            var positions = new Vector3[t.Length];
            var normals = new Vector3[t.Length];
            var uvs = new Vector2[t.Length];
            var tris = new int[t.Length];
            for (int i = 0; i < t.Length; i += 3)
            {
                Vector3 n = Vector3.Cross(v[t[i + 1]] - v[t[i]], v[t[i + 2]] - v[t[i]]).normalized;
                for (int k = 0; k < 3; k++)
                {
                    positions[i + k] = v[t[i + k]];
                    normals[i + k] = n;
                    uvs[i + k] = new Vector2(positions[i + k].x, positions[i + k].z);
                    tris[i + k] = i + k;
                }
            }
            var mesh = new Mesh { name = smooth.name + "_Faceted", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(tris, 0);
            return mesh;
        }

        static void Primitive(PrimitiveType type)
        {
            var go = GameObject.CreatePrimitive(type);
            var mesh = go.GetComponent<MeshFilter>().sharedMesh;
            UnityEngine.Object.DestroyImmediate(go);
            Small(mesh, type.ToString(), false, true);
        }

        static void Small(Mesh mesh, string label, bool checkArea, bool closed)
        {
            var asset = VGMeshBuilder.Build(mesh);
            string error = asset.Validate();
            int roots = asset.clusters.Count(c => c.parentLodError >= VGConstants.InfiniteError);
            Check(error == null, $"[5] {label}: {asset.SourceTriangleCount} triangles -> {asset.clusters.Length} clusters, {asset.lodLevelCount} levels, {roots} root(s); Validate: {error ?? "ok"}");
            if (checkArea) Cuts(asset, $"[5] {label}", closed);
        }

        static void Dag(VGMeshAsset asset, int sourceTriangles, string label)
        {
            int roots = 0, leaves = 0, lod0 = 0;
            foreach (var c in asset.clusters)
            {
                if (c.parentLodError >= VGConstants.InfiniteError) roots++;
                if (c.LodLevel == 0) { leaves++; lod0 += c.TriangleCount; }
            }
            float ratio = (float)asset.clusters.Length / leaves;
            Check(roots <= 4 && ratio <= 2.2f && lod0 == sourceTriangles,
                $"{label} {roots} root cluster(s), {asset.clusters.Length} clusters / {leaves} leaves = {ratio:F2}, LOD0 {lod0} / source {sourceTriangles} triangles, {asset.lodLevelCount} levels");
        }

        // LOD cuts at 5 distances: area close to LOD 0, fewer triangles farther away, and no cracks.
        static void Cuts(VGMeshAsset asset, string label, bool closed)
        {
            bool ok = CutsOk(asset, closed, out string log);
            Check(ok, $"{label} cuts {log}");
        }

        /// <summary>LOD cuts at 1.2 to 16 bounding radii: area within 2% of LOD 0, triangles never rising, and (closed) no open edges.</summary>
        public static bool CutsOk(VGMeshAsset asset, bool closed, out string report)
        {
            var instance = VGLodMath.MakeInstance(Matrix4x4.identity, asset.bounds, 0, (uint)asset.clusters.Length, 0, 0);
            float lodScale = VGLodMath.LodScale(Matrix4x4.Perspective(60f, 16f / 9f, 0.1f, 1000f), 1080f);
            float radius = asset.bounds.extents.magnitude;
            double lod0 = Measure(asset, c => c.LodLevel == 0, out int lod0Triangles, out int lod0Open);
            int previous = int.MaxValue;
            bool ok = true;
            var log = new List<string>();
            foreach (float k in new[] { 1.2f, 2f, 4f, 8f, 16f })
            {
                Vector3 camera = asset.bounds.center + new Vector3(0.3f, 0.5f, -0.8f).normalized * (radius * k);
                double area = Measure(asset, c => VGLodMath.IsClusterSelected(c, instance, camera, 0.1f, lodScale, 1f), out int triangles, out int open);
                double diff = (area - lod0) / lod0;
                bool cracks = closed && (lod0Open != 0 || open != 0);
                ok &= Math.Abs(diff) <= 0.02 && triangles <= previous && triangles > 0 && !cracks;
                previous = triangles;
                log.Add($"{k}r: {triangles} tris, area {diff * 100:+0.00;-0.00}%{(closed ? $", {open} open edges" : "")}");
            }
            report = $"(LOD0 {lod0Triangles} tris): {string.Join(" | ", log)}";
            return ok;
        }

        // Surface area, triangle count and number of unmatched edges (by exact position) of a set of clusters.
        static double Measure(VGMeshAsset a, Func<VGCluster, bool> select, out int triangles, out int openEdges)
        {
            double area = 0;
            triangles = 0;
            var ids = new Dictionary<(float, float, float), int>();
            var edges = new Dictionary<long, int>();
            var p = new Vector3[3];
            var id = new int[3];
            foreach (var c in a.clusters)
            {
                if (!select(c)) continue;
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(a.triangles[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    for (int k = 0; k < 3; k++)
                    {
                        p[k] = a.vertices[c.vertexOffset + (k == 0 ? i0 : k == 1 ? i1 : i2)].position;
                        var key = (p[k].x, p[k].y, p[k].z);
                        if (!ids.TryGetValue(key, out id[k])) ids.Add(key, id[k] = ids.Count);
                    }
                    area += 0.5 * Vector3.Cross(p[1] - p[0], p[2] - p[0]).magnitude;
                    for (int k = 0; k < 3; k++)
                    {
                        int from = id[k], to = id[(k + 1) % 3];
                        long edge = ((long)Math.Min(from, to) << 32) | (uint)Math.Max(from, to);
                        edges.TryGetValue(edge, out int n);
                        edges[edge] = n + (from < to ? 1 : -1);
                    }
                    triangles++;
                }
            }
            openEdges = 0;
            foreach (var n in edges.Values) if (n != 0) openEdges++;
            return area;
        }

        // Cube-sphere with low-frequency displacement, welded on an integer lattice: 12 n^2 triangles.
        static Mesh DisplacedSphere(int n)
        {
            var ids = new Dictionary<(int, int, int), int>();
            var positions = new List<Vector3>();
            var triangles = new List<int>();
            int Vertex(int x, int y, int z)
            {
                if (ids.TryGetValue((x, y, z), out int i)) return i;
                var d = new Vector3(x, y, z).normalized;
                float h = 1f + 0.08f * Mathf.Sin(5f * d.x) * Mathf.Sin(4f * d.y) * Mathf.Sin(6f * d.z) + 0.02f * Mathf.Sin(17f * d.x + 11f * d.y);
                ids.Add((x, y, z), positions.Count);
                positions.Add(d * h);
                return positions.Count - 1;
            }
            for (int axis = 0; axis < 3; axis++)
            for (int side = -1; side <= 1; side += 2)
            for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
            {
                int At(int u, int v)
                {
                    var q = new int[3];
                    q[axis] = side * n;
                    q[(axis + 1) % 3] = 2 * u - n;
                    q[(axis + 2) % 3] = 2 * v - n;
                    return Vertex(q[0], q[1], q[2]);
                }
                int a = At(i, j), b = At(i + 1, j), c = At(i + 1, j + 1), d = At(i, j + 1);
                if (side > 0) triangles.AddRange(new[] { a, b, c, a, c, d });
                else triangles.AddRange(new[] { a, c, b, a, d, c });
            }
            var mesh = new Mesh { name = $"VGSphere{n}", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            return mesh;
        }

        static Mesh OpenGrid(int n)
        {
            var positions = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++)
            {
                float x = 10f * i / n - 5f, z = 10f * j / n - 5f;
                positions.Add(new Vector3(x, 0.4f * Mathf.Sin(x) * Mathf.Cos(z), z));
                uvs.Add(new Vector2((float)i / n, (float)j / n));
            }
            for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
            {
                int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
                triangles.AddRange(new[] { a, c, d, a, d, b });
            }
            var mesh = new Mesh { name = $"VGGrid{n}", indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(positions);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            return mesh;
        }
    }
}
