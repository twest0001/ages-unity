// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: GPU checks of the mesh casters (track D brief, M2).
using System;
using System.Collections.Generic;
using Ages.Shadows.Casters;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using VirtualGeometry;
using Object = UnityEngine.Object;

namespace Ages.Shadows.Tests.Casters
{
    /// <summary>A hand-built page table over mip 3 of one full map (16 x 16 pages).</summary>
    sealed class SyntheticPages : IDisposable
    {
        public const int VsmId = 8192, Mip = 3, Pages = 16, Size = Pages * 128;
        const int TableWidth = 256, TableHeight = 192, EntryX = 128 + 96, EntryY = 128;

        public readonly GraphicsBuffer Constants, Rects;
        public readonly RenderTexture Table, Flags;

        /// <param name="physical">Physical page of a virtual page.</param>
        /// <param name="flags">Page flags, 0 = unmapped.</param>
        /// <param name="rectMaxX">Last page column inside the uncached rect.</param>
        public SyntheticPages(Func<int, int, Vector2Int> physical, Func<int, int, uint> flags, int rectMaxX,
                              bool staticSlice)
        {
            var constants = new uint[AgesVsmConstants.FrameConstantWords];
            constants[0] = 1;                          // full maps
            constants[4] = staticSlice ? 1u : 0u;      // static slice
            constants[20] = 1;                         // page table: two maps per row
            constants[21] = 1;
            Constants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, constants.Length / 4, 16);
            Constants.SetData(constants);

            var rects = new uint[(VsmId + 1) * 8 * 4];
            int r = (VsmId * 8 + Mip) * 4;
            rects[r + 2] = (uint)rectMaxX;
            rects[r + 3] = Pages - 1;
            Rects = new GraphicsBuffer(GraphicsBuffer.Target.Structured, rects.Length / 4, 16);
            Rects.SetData(rects);

            var table = new uint[TableWidth * TableHeight];
            var flag = new uint[TableWidth * TableHeight];
            for (int y = 0; y < Pages; y++)
                for (int x = 0; x < Pages; x++)
                {
                    uint f = flags(x, y);
                    if (f == 0)
                        continue;
                    int at = (EntryY + y) * TableWidth + EntryX + x;
                    var p = physical(x, y);
                    table[at] = (uint)(p.y << 10 | p.x) | 0xC0000000u;
                    flag[at] = f;
                }
            Table = Gpu.UIntTexture(TableWidth, TableHeight, table);

            // The flags carry a mip chain of ORs for the hierarchical page tests.
            var mips = new List<uint[]> { flag };
            for (int width = TableWidth, height = TableHeight; width > 1 || height > 1;)
            {
                int w = Math.Max(1, width >> 1), h = Math.Max(1, height >> 1);
                var next = new uint[w * h];
                for (int y = 0; y < height; y++)
                    for (int x = 0; x < width; x++)
                        next[Math.Min(y >> 1, h - 1) * w + Math.Min(x >> 1, w - 1)] |= mips[mips.Count - 1][y * width + x];
                mips.Add(next);
                width = w;
                height = h;
            }
            Flags = Gpu.UIntTexture(TableWidth, TableHeight, mips.ToArray());
        }

        /// <summary>Every page mapped to itself and uncached.</summary>
        public static SyntheticPages Identity() =>
            new SyntheticPages((x, y) => new Vector2Int(x, y), (x, y) => 3u, Pages - 1, false);

        public void Dispose()
        {
            Constants.Dispose();
            Rects.Dispose();
            Gpu.Destroy(Table);
            Gpu.Destroy(Flags);
        }
    }

    /// <summary>A fresh Unity scene with the mesh backend over it.</summary>
    sealed class MeshScene : IDisposable
    {
        public readonly TestRegistry Registry = new TestRegistry();
        public readonly AgesVsmMeshCasters Backend = new AgesVsmMeshCasters();
        public readonly AgesVsmMeshRasterizer Raster;
        public GraphicsBuffer Instances;
        readonly Material m_Opaque;
        readonly List<Object> m_Owned = new List<Object>();
        readonly int m_RescanInterval;

        public MeshScene()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            ShaderUtil.allowAsyncCompilation = false;
            m_RescanInterval = AgesVsmMeshCasters.RescanInterval;
            AgesVsmMeshCasters.RescanInterval = 1;

            var cull = Resources.Load<ComputeShader>("AgesVsm/AgesVsmMeshCasterCull");
            var depth = Resources.Load<Shader>("AgesVsm/AgesVsmShadowDepth");
            CasterValidator.Require(cull != null && depth != null, "mesh caster shaders are missing");
            foreach (var m in ShaderUtil.GetComputeShaderMessages(cull))
                CasterValidator.Require(m.severity != UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error,
                                        $"cull: {m.message} ({m.file}:{m.line})");
            foreach (var m in ShaderUtil.GetShaderMessages(depth))
                CasterValidator.Require(m.severity != UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error,
                                        $"depth: {m.message} ({m.file}:{m.line})");
            CasterValidator.Require(Backend.IsSupported, "mesh casters are not supported on this device");
            Raster = new AgesVsmMeshRasterizer(cull, depth);

            var lit = Shader.Find("Universal Render Pipeline/Lit");
            CasterValidator.Require(lit != null, "URP Lit is missing");
            m_Opaque = Own(new Material(lit));
        }

        public T Own<T>(T o) where T : Object
        {
            m_Owned.Add(o);
            return o;
        }

        public GameObject Primitive(PrimitiveType type, Vector3 position, Vector3 euler, Vector3 scale)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.SetPositionAndRotation(position, Quaternion.Euler(euler));
            go.transform.localScale = scale;
            go.GetComponent<MeshRenderer>().sharedMaterial = m_Opaque;
            return go;
        }

        public Material Opaque => m_Opaque;

        public void Sync()
        {
            Backend.SyncCasters(Registry);
            int count = 1;
            foreach (var c in Registry.Casters.Values)
                count = Math.Max(count, c.First + c.Records.Length);
            var data = new AgesVsmGpuInstance[count];
            foreach (var c in Registry.Casters.Values)
                c.Records.CopyTo(data, c.First);
            Instances?.Dispose();
            Instances = Gpu.Structured(data);
        }

        /// <summary>Rasters the current draws into the pool.</summary>
        public void Draw(GraphicsBuffer views, GraphicsBuffer bits, SyntheticPages pages, TestPool pool,
                         bool staticSeparate = false)
        {
            using var cmd = new CommandBuffer { name = "AgesVsm mesh test" };
            Raster.Record(cmd, new AgesVsmMeshRasterizer.Inputs
            {
                Draws = Backend.Draws,
                DrawItems = Backend.DrawItemBuffer(),
                DrawItemCount = Backend.DrawItems.Count,
                RasterViews = views,
                ViewCount = 1,
                Instances = Instances,
                DynamicPrimitives = bits,
                Constants = pages.Constants,
                UncachedPageRects = pages.Rects,
                Pool = pool.Texture,
                PageTable = pages.Table,
                PageFlags = pages.Flags,
                StaticSeparate = staticSeparate,
            });
            Graphics.ExecuteCommandBuffer(cmd);
        }

        public void Dispose()
        {
            AgesVsmMeshCasters.RescanInterval = m_RescanInterval;
            Raster.Dispose();
            Backend.Dispose();
            Instances?.Dispose();
            foreach (var o in m_Owned)
                Object.DestroyImmediate(o);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        }
    }

    static class MeshCasterTests
    {
        static unsafe float AsFloat(uint v) => *(float*)&v;

        static TestView View(float half) =>
            TestView.Down(Vector2.zero, half, -8f, 8f, SyntheticPages.Mip, SyntheticPages.VsmId);

        // Double-precision world positions, rasterised on the CPU.
        internal static void Reference(ReferenceRaster target, TestView view, Vector3[] world, int[] triangles)
        {
            var p = new double[9];
            for (int t = 0; t < triangles.Length; t += 3)
            {
                for (int k = 0; k < 3; k++)
                {
                    var w = world[triangles[t + k]];
                    view.Project(w.x, w.y, w.z, out p[k * 3], out p[k * 3 + 1], out p[k * 3 + 2]);
                }
                target.Triangle(p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8]);
            }
        }

        internal static Vector3[] World(Vector3[] local, Matrix4x4 at) => Array.ConvertAll(local, v => at.MultiplyPoint3x4(v));

        internal static string Compare(string label, uint[] gpu, ReferenceRaster reference, int minCovered)
        {
            int covered = 0, both = 0, close = 0, strict = 0, edgeOnly = 0, wrong = 0;
            float excess = 0;   // worst difference beyond the snapping allowance
            for (int i = 0; i < gpu.Length; i++)
            {
                bool g = gpu[i] != 0, r = reference.Depth[i] > 0;
                if (g || r) covered++;
                if (g && r)
                {
                    both++;
                    float difference = Mathf.Abs(AsFloat(gpu[i]) - reference.Depth[i]);
                    if (difference <= 1e-5f) strict++;
                    if (difference <= 1e-5f + reference.Snapping(i)) close++;
                    excess = Mathf.Max(excess, difference - reference.Snapping(i));
                }
                else if (g || r)
                {
                    if (reference.OnEdge[i]) edgeOnly++;
                    else wrong++;
                }
            }
            string info = $"{label}: {covered} texels, depth within 1e-5 on {strict}/{both} " +
                          $"({close} allowing one subpixel of snapping), " +
                          $"coverage differs on {edgeOnly} edge texels and {wrong} others, " +
                          $"worst difference beyond allowance {excess:G3}";
            CasterValidator.Require(covered >= minCovered && close >= both * 0.999 && wrong == 0, info);
            return info;
        }

        // Windows of 4 x 4 pages over the pages a renderer's bounds touch.
        static int Windows(TestView view, Bounds local, Matrix4x4 at)
        {
            var centre = at.MultiplyPoint3x4(local.center);
            var e = local.extents;
            var extent = new Vector3(
                Mathf.Abs(at.m00) * e.x + Mathf.Abs(at.m01) * e.y + Mathf.Abs(at.m02) * e.z,
                Mathf.Abs(at.m10) * e.x + Mathf.Abs(at.m11) * e.y + Mathf.Abs(at.m12) * e.z,
                Mathf.Abs(at.m20) * e.x + Mathf.Abs(at.m21) * e.y + Mathf.Abs(at.m22) * e.z);
            view.Project(centre.x, centre.y, centre.z, out double u, out double v, out _);
            double half = 0.5 * view.Resolution;
            double du = (Math.Abs(view.RowX.x) * extent.x + Math.Abs(view.RowX.y) * extent.y + Math.Abs(view.RowX.z) * extent.z) * half;
            double dv = (Math.Abs(view.RowY.x) * extent.x + Math.Abs(view.RowY.y) * extent.y + Math.Abs(view.RowY.z) * extent.z) * half;
            int Page(double texel) => (int)Math.Min(Math.Max(Math.Floor(texel), 0), view.Resolution - 1) >> 7;
            int w = Page(u + du) - Page(u - du) + 1, h = Page(v + dv) - Page(v - dv) + 1;
            return ((w + 3) / 4) * ((h + 3) / 4);
        }

        internal static VGMeshAsset AsClusters(Mesh mesh)
        {
            var asset = ScriptableObject.CreateInstance<VGMeshAsset>();
            asset.name = "AgesVsmTestCube";
            var positions = mesh.vertices;
            var indices = mesh.triangles;
            asset.vertices = Array.ConvertAll(positions, v => new VGVertex { position = v, normalOct = VGPacking.EncodeOctNormal(Vector3.up) });
            asset.triangles = new uint[indices.Length / 3];
            for (int t = 0; t < asset.triangles.Length; t++)
                asset.triangles[t] = VGPacking.PackTriangle(indices[t * 3], indices[t * 3 + 1], indices[t * 3 + 2]);
            asset.bounds = mesh.bounds;
            var sphere = new Vector4(0, 0, 0, mesh.bounds.extents.magnitude);
            asset.clusters = new[]
            {
                new VGCluster
                {
                    boundsExtents = mesh.bounds.extents, lodSphere = sphere, parentLodSphere = sphere,
                    parentLodError = VGConstants.InfiniteError,
                    counts = VGCluster.PackCounts(positions.Length, asset.triangles.Length),
                    groupIndex = VGConstants.InvalidIndex,
                }
            };
            asset.lodLevelCount = 1;
            return asset;
        }

        public static void CubeMatchesClusterPath()
        {
            using var scene = new MeshScene();
            var cube = scene.Primitive(PrimitiveType.Cube, new Vector3(0.3f, 0.2f, -0.4f), new Vector3(20, 35, 10),
                                       new Vector3(6, 2, 4));
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            var at = cube.transform.localToWorldMatrix;
            scene.Sync();

            var view = View(8f);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[1]);
            using var pages = SyntheticPages.Identity();
            using var pool = new TestPool(SyntheticPages.Size, SyntheticPages.Size, 1);
            scene.Draw(views, bits, pages, pool);

            var reference = new ReferenceRaster(SyntheticPages.Size);
            Reference(reference, view, World(mesh.vertices, at), mesh.triangles);
            var gpu = pool.Read(0);
            CasterValidator.Note(Compare("cube against the CPU", gpu, reference, 100000));

            int windows = Windows(view, mesh.bounds, at);
            var args = Gpu.Read<uint>(scene.Raster.DrawArgs);
            var stats = Gpu.Read<uint>(scene.Raster.Stats);
            CasterValidator.Require(windows > 1 && args[1] == windows && stats[7] == windows,
                                    $"draw instance count {args[1]} (stat {stats[7]}), expected 1 instance x {windows} windows");
            CasterValidator.Note($"draw count 1 instance x {windows} windows = {args[1]}");

            // The same triangles as one virtual-geometry cluster.
            using (var clusters = new ClusterScene((AsClusters(mesh), at)))
            {
                using var raster = new Ages.Shadows.Casters.Clusters.AgesVsmClusterRasterizer(
                    AssetDatabase.LoadAssetAtPath<ComputeShader>(
                        "Packages/com.twest.ages.shadows/Shaders/Tests/Casters/AgesVsmClusterRasterStub.compute"));
                using var other = new TestPool(SyntheticPages.Size, SyntheticPages.Size, 1);
                using var cmd = new CommandBuffer { name = "AgesVsm cluster reference" };
                raster.Record(cmd, clusters.Inputs(views, bits, other, 1));
                Graphics.ExecuteCommandBuffer(cmd);
                var data = other.Read(0);
                var asReference = new ReferenceRaster(SyntheticPages.Size);
                for (int i = 0; i < data.Length; i++)
                {
                    asReference.Depth[i] = AsFloat(data[i]);
                    asReference.OnEdge[i] = reference.OnEdge[i];
                    asReference.Slope[i] = reference.Slope[i];
                }
                CasterValidator.Note(Compare("cube against the cluster path", gpu, asReference, 100000));
            }
        }

        // A two-bone column: the lower ring follows bone 0, the upper bone 1.
        internal static SkinnedMeshRenderer Column(MeshScene scene, out Transform bone1)
        {
            var root = new GameObject("AgesVsmSkinned");
            root.transform.SetPositionAndRotation(new Vector3(-2f, 0.5f, 0.25f), Quaternion.Euler(0, 25f, -80f));
            root.transform.localScale = Vector3.one * 1.5f;
            var bone0 = new GameObject("bone0").transform;
            bone0.SetParent(root.transform, false);
            bone1 = new GameObject("bone1").transform;
            bone1.SetParent(bone0, false);
            bone1.localPosition = new Vector3(0, 2, 0);

            var vertices = new List<Vector3>();
            var weights = new List<BoneWeight>();
            for (int ring = 0; ring < 3; ring++)
                for (int corner = 0; corner < 4; corner++)
                {
                    vertices.Add(new Vector3(corner is 1 or 2 ? 0.5f : -0.5f, ring * 2, corner >= 2 ? 0.5f : -0.5f));
                    weights.Add(new BoneWeight
                    {
                        boneIndex0 = 0, weight0 = 1f - ring * 0.5f, boneIndex1 = 1, weight1 = ring * 0.5f,
                    });
                }
            var triangles = new List<int>();
            for (int ring = 0; ring < 2; ring++)
                for (int corner = 0; corner < 4; corner++)
                {
                    int a = ring * 4 + corner, b = ring * 4 + (corner + 1) % 4;
                    triangles.AddRange(new[] { a, a + 4, b, b, a + 4, b + 4 });
                }
            triangles.AddRange(new[] { 0, 1, 2, 0, 2, 3, 8, 10, 9, 8, 11, 10 });

            var mesh = scene.Own(new Mesh { name = "AgesVsmColumn" });
            mesh.SetVertices(vertices);
            mesh.SetTriangles(triangles, 0);
            mesh.boneWeights = weights.ToArray();
            mesh.bindposes = new[]
            {
                bone0.worldToLocalMatrix * root.transform.localToWorldMatrix,
                bone1.worldToLocalMatrix * root.transform.localToWorldMatrix,
            };
            mesh.RecalculateBounds();

            var skin = root.AddComponent<SkinnedMeshRenderer>();
            skin.sharedMesh = mesh;
            skin.bones = new[] { bone0, bone1 };
            skin.rootBone = bone0;
            skin.sharedMaterial = scene.Opaque;
            return skin;
        }

        static Vector3[] Skinned(SkinnedMeshRenderer skin)
        {
            var mesh = skin.sharedMesh;
            var bones = skin.bones;
            var binds = mesh.bindposes;
            var weights = mesh.boneWeights;
            var vertices = mesh.vertices;
            var world = new Vector3[vertices.Length];
            for (int i = 0; i < vertices.Length; i++)
            {
                var w = weights[i];
                world[i] = (bones[w.boneIndex0].localToWorldMatrix * binds[w.boneIndex0]).MultiplyPoint3x4(vertices[i]) * w.weight0 +
                           (bones[w.boneIndex1].localToWorldMatrix * binds[w.boneIndex1]).MultiplyPoint3x4(vertices[i]) * w.weight1;
            }
            return world;
        }

        public static void SkinnedMatchesCpu()
        {
            using var scene = new MeshScene();
            var skin = Column(scene, out var bone1);
            bone1.localRotation = Quaternion.Euler(0, 0, 35f);
            scene.Sync();
            CasterValidator.Require(scene.Registry.Casters.Count == 1, "the skinned mesh has no caster");

            var view = View(8f);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[1]);
            using var pages = SyntheticPages.Identity();
            using var pool = new TestPool(SyntheticPages.Size, SyntheticPages.Size, 1);

            // Two poses: the second sync must pick up the bone movement.
            foreach (float bend in new[] { 35f, -50f })
            {
                bone1.localRotation = Quaternion.Euler(10f, 0, bend);
                scene.Sync();
                pool.Fill(0);
                scene.Draw(views, bits, pages, pool);
                var reference = new ReferenceRaster(SyntheticPages.Size);
                Reference(reference, view, Skinned(skin), skin.sharedMesh.triangles);
                CasterValidator.Note(Compare($"skinned, bend {bend}", pool.Read(0), reference, 50000));
            }
            foreach (var c in scene.Registry.Casters.Values)
                CasterValidator.Require((c.Info.Flags & AgesVsmCasterFlags.Deformable) != 0 &&
                                        c.Info.Invalidation == AgesVsmInvalidation.Always,
                                        "a skinned caster must be deformable and always invalidate");
        }

        public static void CacheDiscipline()
        {
            const uint sentinel = 1;
            const int rectMaxX = 11, size = SyntheticPages.Size, pageCount = SyntheticPages.Pages;
            static Vector2Int Physical(int x, int y) => new Vector2Int(SyntheticPages.Pages - 1 - x, y ^ 5);
            // 0 dynamic uncached, 1 cached, 2 static uncached, 3 unmapped
            static int Kind(int x, int y) => (x + y * 2) % 4;

            using var scene = new MeshScene();
            var plane = scene.Primitive(PrimitiveType.Plane, new Vector3(0.3f, 0.2f, -0.4f), new Vector3(8, 17, 0),
                                        new Vector3(3, 1, 3));
            var mesh = plane.GetComponent<MeshFilter>().sharedMesh;
            scene.Sync();

            var view = View(20f);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var pages = new SyntheticPages(
                Physical, (x, y) => Kind(x, y) switch { 0 => 3u, 1 => 1u, 2 => 5u, _ => 0u }, rectMaxX, true);
            var reference = new ReferenceRaster(size);
            Reference(reference, view, World(mesh.vertices, plane.transform.localToWorldMatrix), mesh.triangles);

            using var pool = new TestPool(size, size, 2, sentinel);
            foreach (bool dynamicCaster in new[] { false, true })
            {
                pool.Fill(sentinel);
                using var bits = Gpu.Structured(new uint[] { dynamicCaster ? 1u : 0u });
                scene.Draw(views, bits, pages, pool, true);

                var slices = new[] { pool.Read(0), pool.Read(1) };
                int written = 0, wrong = 0, disturbed = 0, checkedTexels = 0;
                for (int s = 0; s < 2; s++)
                    for (int y = 0; y < pageCount; y++)
                        for (int x = 0; x < pageCount; x++)
                        {
                            bool drawn = x <= rectMaxX &&
                                         (dynamicCaster ? s == 0 && Kind(x, y) == 0 : s == 1 && Kind(x, y) == 2);
                            var at = Physical(x, y);
                            for (int v = 0; v < 128; v++)
                                for (int u = 0; u < 128; u++)
                                {
                                    int source = (y * 128 + v) * size + x * 128 + u;
                                    uint got = slices[s][(at.y * 128 + v) * size + at.x * 128 + u];
                                    if (!drawn)
                                    {
                                        if (got != sentinel) disturbed++;
                                        continue;
                                    }
                                    checkedTexels++;
                                    float want = reference.Depth[source];
                                    if (want > 0) written++;
                                    bool ok = want > 0 ? got != sentinel && Mathf.Abs(AsFloat(got) - want) <= 1e-5f : got == sentinel;
                                    if (!ok && !reference.OnEdge[source]) wrong++;
                                }
                        }
                string who = dynamicCaster ? "dynamic" : "static";
                string info = $"{who} caster: {written} texels drawn in uncached pages ({wrong} wrong), {disturbed} texels written elsewhere";
                CasterValidator.Require(written > 50000 && disturbed == 0 && wrong <= checkedTexels / 1000, info);
                CasterValidator.Note(info);
            }
        }

        // What the renderers' state does to the registry.
        public static void SyncFollowsRenderers()
        {
            using var scene = new MeshScene();
            var r = scene.Registry;
            var a = scene.Primitive(PrimitiveType.Cube, Vector3.zero, Vector3.zero, Vector3.one);
            var b = scene.Primitive(PrimitiveType.Cube, new Vector3(3, 0, 0), Vector3.zero, Vector3.one);
            var renderer = b.GetComponent<MeshRenderer>();

            scene.Sync();
            CasterValidator.Require(r.Added == 2 && scene.Backend.CasterCount == 2, $"added {r.Added}");
            CasterValidator.Require(scene.Backend.Draws.Count == 1 && scene.Backend.DrawItems.Count == 2,
                                    "two cubes should share one indirect draw");
            scene.Sync();
            CasterValidator.Require(r.Added == 2 && r.Updated == 0 && r.Removed == 0, "a still scene changed something");

            b.transform.position = new Vector3(4, 0, 0);
            scene.Sync();
            CasterValidator.Require(r.Updated == 1, $"a move made {r.Updated} updates");

            renderer.shadowCastingMode = ShadowCastingMode.ShadowsOnly;
            scene.Sync();
            int hidden = 0;
            foreach (var c in r.Casters.Values)
                if ((c.Info.Flags & AgesVsmCasterFlags.Hidden) != 0) hidden++;
            CasterValidator.Require(hidden == 1, "ShadowsOnly should set Hidden");

            renderer.shadowCastingMode = ShadowCastingMode.Off;
            scene.Sync();
            CasterValidator.Require(r.Casters.Count == 1 && scene.Backend.DrawItems.Count == 1, "casting Off kept the caster");
            renderer.shadowCastingMode = ShadowCastingMode.On;
            scene.Sync();
            CasterValidator.Require(r.Casters.Count == 2, "casting On did not bring it back");

            var glass = scene.Own(new Material(scene.Opaque) { renderQueue = (int)RenderQueue.Transparent });
            renderer.sharedMaterial = glass;
            scene.Sync();
            CasterValidator.Require(r.Casters.Count == 1, "a transparent material casts");
            renderer.sharedMaterial = scene.Opaque;

            b.SetActive(false);
            scene.Sync();
            CasterValidator.Require(r.Casters.Count == 1, "an inactive object casts");
            b.SetActive(true);
            scene.Sync();
            Object.DestroyImmediate(b);
            scene.Sync();
            CasterValidator.Require(r.Casters.Count == 1 && scene.Backend.CasterCount == 1, "a destroyed object casts");

            Lods(scene, a);
            CasterValidator.Note("move, casting mode, transparency, activity, destruction and LOD groups are followed");
        }

        static void Lods(MeshScene scene, GameObject near)
        {
            float bias = QualitySettings.lodBias;
            QualitySettings.lodBias = 1f;
            try
            {
                var far = scene.Primitive(PrimitiveType.Sphere, Vector3.zero, Vector3.zero, Vector3.one);
                var group = new GameObject("lods").AddComponent<LODGroup>();
                near.transform.SetParent(group.transform);
                far.transform.SetParent(group.transform);
                group.SetLODs(new[]
                {
                    new LOD(0.5f, new Renderer[] { near.GetComponent<MeshRenderer>() }),
                    new LOD(0.05f, new Renderer[] { far.GetComponent<MeshRenderer>() }),
                });
                group.RecalculateBounds();
                var camera = new GameObject("camera") { tag = "MainCamera" }.AddComponent<Camera>();
                camera.fieldOfView = 60f;

                var sphere = far.GetComponent<MeshFilter>().sharedMesh;
                var cube = near.GetComponent<MeshFilter>().sharedMesh;
                void At(float distance, Mesh expected, string where)
                {
                    camera.transform.position = new Vector3(0, 0, -distance);
                    scene.Sync();
                    var draws = scene.Backend.Draws;
                    bool ok = expected == null ? draws.Count == 0 : draws.Count == 1 && draws[0].Mesh == expected;
                    CasterValidator.Require(ok, $"LOD {where}: {draws.Count} draws" +
                                                (draws.Count > 0 ? " of " + draws[0].Mesh.name : ""));
                }
                At(1f, cube, "near");
                At(8f, sphere, "far");
                At(200f, null, "beyond the last level");
            }
            finally
            {
                QualitySettings.lodBias = bias;
            }
        }
    }
}
