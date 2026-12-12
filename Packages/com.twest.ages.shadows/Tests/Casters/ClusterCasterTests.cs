// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: GPU checks of the cluster casters (track D brief, M1).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Ages.Shadows.Casters.Clusters;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using VirtualGeometry;

namespace Ages.Shadows.Tests.Casters
{
    /// <summary>One VG scene with its casters, ready to raster into a test pool.</summary>
    sealed class ClusterScene : IDisposable
    {
        public readonly List<int> Handles = new List<int>();
        public readonly TestRegistry Registry = new TestRegistry();
        public readonly AgesVsmClusterCasters Backend = new AgesVsmClusterCasters();
        public GraphicsBuffer Instances;   // uint2 per VG instance

        public ClusterScene(params (VGMeshAsset mesh, Matrix4x4 at)[] content)
        {
            foreach (var (mesh, at) in content)
                Handles.Add(VGScene.AddInstance(mesh, at));
            Sync();
        }

        public void Sync()
        {
            Backend.SyncCasters(Registry);
            var data = new uint[Mathf.Max(1, VGScene.InstanceCount) * 2];
            unsafe
            {
                foreach (var c in Registry.Casters.Values)
                {
                    var r = c.Records[0];
                    data[r.user[0] * 2] = r.primitive_index;
                    data[r.user[0] * 2 + 1] = 1;
                }
            }
            Instances?.Dispose();
            Instances = new GraphicsBuffer(GraphicsBuffer.Target.Structured, data.Length / 2, 8);
            Instances.SetData(data);
        }

        public AgesVsmClusterRasterizer.Inputs Inputs(GraphicsBuffer views, GraphicsBuffer dynamicBits, TestPool pool,
                                                      int viewCount, float threshold = 1f) =>
            new AgesVsmClusterRasterizer.Inputs
            {
                Clusters = VGScene.ClusterBuffer,
                Vertices = VGScene.VertexBuffer,
                Triangles = VGScene.TriangleBuffer,
                VgInstances = VGScene.InstanceBuffer,
                RasterViews = views,
                ClusterInstances = Instances,
                DynamicPrimitives = dynamicBits,
                Pool = pool.Texture,
                ViewCount = viewCount,
                InstanceCount = VGScene.InstanceCount,
                LodThresholdTexels = threshold,
            };

        public void Dispose()
        {
            foreach (var h in Handles)
                VGScene.RemoveInstance(h);
            Backend.Dispose();
            Instances?.Dispose();
        }
    }

    static class ClusterCasterTests
    {
        const string StubPath = "Packages/com.twest.ages.shadows/Shaders/Tests/Casters/AgesVsmClusterRasterStub.compute";
        const string RealPath = "Packages/com.twest.ages.shadows/Casters.Clusters/Resources/AgesVsm/AgesVsmClusterRaster.compute";

        static ComputeShader Load(string path)
        {
            var cs = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            CasterValidator.Require(cs != null, $"missing {path}");
            foreach (var m in ShaderUtil.GetComputeShaderMessages(cs))
                CasterValidator.Require(m.severity != UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error,
                                        $"{path}: {m.message} ({m.file}:{m.line})");
            CasterValidator.Require(AgesVsmClusterRasterizer.IsSupported(cs), $"{path}: kernels not supported");
            return cs;
        }

        static void Run(AgesVsmClusterRasterizer r, in AgesVsmClusterRasterizer.Inputs inputs)
        {
            using var cmd = new CommandBuffer { name = "AgesVsm test raster" };
            r.Record(cmd, inputs);
            Graphics.ExecuteCommandBuffer(cmd);
        }

        static VGMeshAsset Terrain() => VGStubMeshFactory.CreateTerrainDag(5, 32f, 2f);

        static Matrix4x4 TerrainAt => Matrix4x4.TRS(new Vector3(0.3f, 0.2f, -0.4f), Quaternion.Euler(0, 11f, 0), Vector3.one);

        // The orthographic cut, as the shader states it.
        static List<int> Cut(VGMeshAsset mesh, float maxScale, float lodScale, float threshold)
        {
            var cut = new List<int>();
            for (int i = 0; i < mesh.clusters.Length; i++)
            {
                var c = mesh.clusters[i];
                if (c.lodError * maxScale * lodScale <= threshold && c.parentLodError * maxScale * lodScale > threshold)
                    cut.Add(i);
            }
            return cut;
        }

        static void Reference(ReferenceRaster target, VGMeshAsset mesh, Matrix4x4 at, TestView view, List<int> clusters)
        {
            foreach (int ci in clusters)
            {
                var c = mesh.clusters[ci];
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    VGPacking.UnpackTriangle(mesh.triangles[c.triangleOffset + t], out int i0, out int i1, out int i2);
                    var p = new double[9];
                    var index = new[] { i0, i1, i2 };
                    for (int k = 0; k < 3; k++)
                    {
                        var l = mesh.vertices[c.vertexOffset + index[k]].position;
                        double x = (double)at.m00 * l.x + (double)at.m01 * l.y + (double)at.m02 * l.z + at.m03;
                        double y = (double)at.m10 * l.x + (double)at.m11 * l.y + (double)at.m12 * l.z + at.m13;
                        double z = (double)at.m20 * l.x + (double)at.m21 * l.y + (double)at.m22 * l.z + at.m23;
                        view.Project(x, y, z, out p[k * 3], out p[k * 3 + 1], out p[k * 3 + 2]);
                    }
                    target.Triangle(p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8]);
                }
            }
        }

        static unsafe float AsFloat(uint v) => *(float*)&v;

        public static void StubRasterMatchesReference()
        {
            // Unrotated, with the terrain's grid on whole subpixels (64 texels
            // per unit), so float and double snap alike: depth must match to 1e-6.
            Matches("grid-aligned", Matrix4x4.Translate(new Vector3(0.25f, 0.1f, -0.5f)), 16f, true);
            // Rotated: a vertex may snap one subpixel apart.
            Matches("rotated", TerrainAt, 20f, false);
        }

        static void Matches(string setup, Matrix4x4 at, float half, bool exact)
        {
            var terrain = Terrain();
            using var scene = new ClusterScene((terrain, at));
            var view = TestView.Down(Vector2.zero, half, -4f, 4f, mip: 3);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[1]);
            using var raster = new AgesVsmClusterRasterizer(Load(StubPath));
            using var pool = new TestPool(view.Resolution, view.Resolution, 1);

            // Threshold 1 picks the leaves (small triangles, one per thread); a
            // huge one picks the root cluster (large triangles, tiled).
            foreach (var (size, threshold) in new[] { ("small triangles", 1f), ("tiled triangles", 1000f) })
            {
                string label = $"{setup}, {size}";
                pool.Fill(0);
                Run(raster, scene.Inputs(views, bits, pool, 1, threshold));
                var counters = Gpu.Read<uint>(raster.Counters);
                var cut = Cut(terrain, 1f, view.LodScale, threshold);
                var reference = new ReferenceRaster(view.Resolution);
                Reference(reference, terrain, at, view, cut);

                var gpu = pool.Read(0);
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
                        if (difference <= 1e-6f) strict++;
                        if (difference <= 1e-6f + (exact ? 0f : reference.Snapping(i))) close++;
                        excess = Mathf.Max(excess, difference - (exact ? 0f : reference.Snapping(i)));
                    }
                    else if (g || r)
                    {
                        if (reference.OnEdge[i]) edgeOnly++;
                        else wrong++;
                    }
                }
                int tiles = (int)counters[AgesVsmClusterRasterizer.CounterTiles];
                string info = $"{label}: {cut.Count} clusters, {covered} texels, depth within 1e-6 on {strict}/{both}" +
                              (exact ? "" : $" ({close} allowing one subpixel of snapping)") +
                              $", coverage differs on {edgeOnly} edge texels and {wrong} others, " +
                              $"{tiles} tiles, worst difference beyond allowance {excess:G3}";
                CasterValidator.Require(counters[AgesVsmClusterRasterizer.CounterPairs] == (uint)cut.Count,
                                        $"{label}: {counters[AgesVsmClusterRasterizer.CounterPairs]} clusters drawn, expected {cut.Count}");
                CasterValidator.Require(covered > 100000 && close >= both * 0.999 && wrong == 0, info);
                CasterValidator.Require(size.StartsWith("small") ? tiles == 0 : tiles > 0, info);
                CasterValidator.Note(info);
            }
        }

        static VGMeshAsset Quad()
        {
            var asset = ScriptableObject.CreateInstance<VGMeshAsset>();
            asset.name = "AgesVsmTestQuad";
            var p = new[] { new Vector3(-1, 0, -1), new Vector3(1, 0, -1), new Vector3(-1, 0, 1), new Vector3(1, 0, 1) };
            asset.vertices = Array.ConvertAll(p, v => new VGVertex { position = v, normalOct = VGPacking.EncodeOctNormal(Vector3.up) });
            asset.triangles = new[] { VGPacking.PackTriangle(0, 2, 3), VGPacking.PackTriangle(0, 3, 1) };
            asset.bounds = new Bounds(Vector3.zero, new Vector3(2, 0, 2));
            var sphere = new Vector4(0, 0, 0, 1.5f);
            asset.clusters = new[]
            {
                new VGCluster
                {
                    boundsExtents = new Vector3(1, 0, 1), lodSphere = sphere, parentLodSphere = sphere,
                    parentLodError = VGConstants.InfiniteError, counts = VGCluster.PackCounts(4, 2),
                    groupIndex = VGConstants.InvalidIndex,
                }
            };
            asset.lodLevelCount = 1;
            return asset;
        }

        public static void LargeQuadTiles()
        {
            const int pages = 40, texels = pages * 128;
            var quad = Quad();
            using var scene = new ClusterScene((quad, Matrix4x4.identity));

            // The quad's [-1, 1] square lands exactly on texels [0, 5120).
            float k = (float)texels / AgesVsmConstants.VirtualResolution;
            var view = TestView.Down(Vector2.zero, 1f, -1f, 1f, mip: 0);
            view.RowX = new Vector4(k, 0, 0, k - 1f);
            view.RowY = new Vector4(0, 0, k, 1f - k);
            view.RowZ = new Vector4(0, 0, 0, 0.5f);
            view.PreViewTranslation = Vector3.zero;
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[1]);
            using var raster = new AgesVsmClusterRasterizer(Load(StubPath));
            using var pool = new TestPool(texels, texels, 1);

            var inputs = scene.Inputs(views, bits, pool, 1);
            Run(raster, inputs);
            var counters = Gpu.Read<uint>(raster.Counters);

            // A page is binned for a triangle when it holds a texel centre of it;
            // the pages the diagonal crosses are binned for both.
            var reference = new int[2];
            for (int py = 0; py < pages; py++)
                for (int px = 0; px < pages; px++)
                {
                    // Texel space: the diagonal runs from (0, 5120) to (5120, 0).
                    if (px * 128 + 0.5 + py * 128 + 0.5 <= texels) reference[0]++;
                    if (px * 128 + 127.5 + py * 128 + 127.5 >= texels) reference[1]++;
                }
            int expected = reference[0] + reference[1];
            int tiles = (int)counters[AgesVsmClusterRasterizer.CounterTiles];

            var data = pool.Read(0);
            uint half = BitConverter.ToUInt32(BitConverter.GetBytes(0.5f), 0);
            int holes = 0;
            for (int i = 0; i < data.Length; i++)
                if (data[i] != half) holes++;
            CasterValidator.Require(holes == 0, $"{holes} texels of {data.Length} not written");
            // Top-left rule: a page the diagonal only touches at a corner is not binned.
            CasterValidator.Require(Math.Abs(tiles - expected) <= pages, $"{tiles} tiles, expected about {expected}");
            CasterValidator.Require(counters[AgesVsmClusterRasterizer.CounterDroppedTiles] == 0, "tiles dropped");

            // Timed here, judged by its own check: speed is not correctness.
            CasterValidator.LargeQuadMs = Time(raster, inputs, 20);
            CasterValidator.Note($"{pages}x{pages} pages: no holes, {tiles} tiles (expected about {expected})");
        }

        public static void LargeQuadTime()
        {
            double ms = CasterValidator.LargeQuadMs;
            string info = $"40x40 pages in {ms:F2} ms on {SystemInfo.graphicsDeviceName}";
            CasterValidator.Require(ms > 0 && ms < 4.0, info);
            CasterValidator.Note(info);
        }

        // Wall time of a batch of rasters, less the cost of the sync that ends it.
        static double Time(AgesVsmClusterRasterizer raster, in AgesVsmClusterRasterizer.Inputs inputs, int runs)
        {
            using var cmd = new CommandBuffer { name = "AgesVsm timing" };
            raster.Record(cmd, inputs);
            Gpu.Read<uint>(raster.Counters);
            var watch = Stopwatch.StartNew();
            Gpu.Read<uint>(raster.Counters);
            double sync = watch.Elapsed.TotalMilliseconds;
            watch.Restart();
            for (int i = 0; i < runs; i++)
                Graphics.ExecuteCommandBuffer(cmd);
            Gpu.Read<uint>(raster.Counters);
            return Math.Max(0, watch.Elapsed.TotalMilliseconds - sync) / runs;
        }

        public static void OrthographicLodCut()
        {
            var terrain = Terrain();
            using var scene = new ClusterScene((terrain, Matrix4x4.identity));
            using var bits = Gpu.Structured(new uint[1]);
            using var raster = new AgesVsmClusterRasterizer(Load(StubPath));
            using var pool = new TestPool(2048, 2048, 1);

            float previous = float.MaxValue;
            int previousCount = 0;
            var lines = new List<string>();
            // Texel size halves each step (texels per world unit double).
            foreach (float lodScale in new[] { 1f, 2f, 4f, 8f, 16f })
            {
                var view = TestView.Down(Vector2.zero, 1024f / lodScale, -4f, 4f, mip: 3);
                using var views = Gpu.Structured(new[] { view.ToRecord() });
                Run(raster, scene.Inputs(views, bits, pool, 1));
                int count = (int)Gpu.Read<uint>(raster.Counters)[AgesVsmClusterRasterizer.CounterPairs];
                var pairs = Gpu.Read<uint>(raster.Pairs);
                var drawn = new List<int>();
                float error = 0;
                for (int i = 0; i < count; i++)
                {
                    int cluster = (int)pairs[i * 4 + 2] - (int)VGScene.Instances[0].firstCluster;
                    drawn.Add(cluster);
                    error = Mathf.Max(error, terrain.clusters[cluster].lodError);
                }
                drawn.Sort();
                var expected = Cut(terrain, 1f, lodScale, 1f);
                // Only clusters the view can see are drawn; at these scales it sees them all.
                CasterValidator.Require(string.Join(",", drawn) == string.Join(",", expected),
                                        $"{lodScale} texels/unit: drew {drawn.Count} clusters, CPU cut has {expected.Count}");
                CasterValidator.Require(error * lodScale <= 1f, $"projected error {error * lodScale} texels at {lodScale}");
                CasterValidator.Require(error <= previous && count >= previousCount, $"cut did not refine at {lodScale}");
                lines.Add($"{count}@{error * lodScale:F2}");
                previous = error;
                previousCount = count;
            }
            CasterValidator.Require(previousCount > 1, "the finest cut is one cluster");
            CasterValidator.Note("clusters@max projected error as texels halve: " + string.Join(" ", lines));
        }

        // The real page access over a hand-built page table: mip 3 of one full map,
        // 16 x 16 pages, with the physical pages shuffled.
        public static void CacheDiscipline()
        {
            const int vsmId = AgesVsmH_MaxSinglePageMaps, mip = 3, pages = 16, size = pages * 128;
            const int tableWidth = 256, tableHeight = 192, entryX = 128 + 96, entryY = 128;
            const uint sentinel = 1;

            var terrain = Terrain();
            using var scene = new ClusterScene((terrain, TerrainAt));
            var view = TestView.Down(Vector2.zero, 20f, -4f, 4f, mip, vsmId);
            view.Flags = AgesVsmH.AGES_VSM_VIEW_FLAG_ORTHO;
            using var views = Gpu.Structured(new[] { view.ToRecord() });

            var constants = new uint[AgesVsmConstants.FrameConstantWords];
            constants[0] = 1;   // full maps
            constants[4] = 1;   // static slice
            constants[20] = 1;  // page table: two maps per row
            constants[21] = 1;
            using var constantBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, constants.Length / 4, 16);
            constantBuffer.SetData(constants);

            var table = new uint[tableWidth * tableHeight];
            var flags = new uint[tableWidth * tableHeight];
            var physical = new Vector2Int[pages, pages];
            for (int y = 0; y < pages; y++)
                for (int x = 0; x < pages; x++)
                {
                    physical[x, y] = new Vector2Int(pages - 1 - x, y ^ 5);
                    int kind = (x + y * 2) % 4;   // 0 dynamic uncached, 1 cached, 2 static uncached, 3 unmapped
                    if (kind == 3)
                        continue;
                    int at = (entryY + y) * tableWidth + entryX + x;
                    table[at] = (uint)(physical[x, y].y << 10 | physical[x, y].x) | 0xC0000000u;
                    flags[at] = kind == 0 ? 3u : kind == 1 ? 1u : 5u;
                }
            var tableTexture = Gpu.UIntTexture(tableWidth, tableHeight, table);
            var flagTexture = Gpu.UIntTexture(tableWidth, tableHeight, flags);

            // Pages right of x = 11 are outside the uncached rect: never written.
            const int rectMaxX = 11;
            var rects = new uint[(vsmId + 1) * 8 * 4];
            int r = (vsmId * 8 + mip) * 4;
            rects[r + 2] = rectMaxX;
            rects[r + 3] = pages - 1;
            using var rectBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, rects.Length / 4, 16);
            rectBuffer.SetData(rects);

            var reference = new ReferenceRaster(size);
            Reference(reference, terrain, TerrainAt, view, Cut(terrain, 1f, view.LodScale, 1f));

            using var raster = new AgesVsmClusterRasterizer(Load(RealPath));
            using var pool = new TestPool(size, size, 2, sentinel);
            foreach (bool dynamicCaster in new[] { false, true })
            {
                pool.Fill(sentinel);
                using var bits = Gpu.Structured(new uint[] { dynamicCaster ? 1u : 0u });
                var inputs = scene.Inputs(views, bits, pool, 1);
                inputs.Constants = constantBuffer;
                inputs.UncachedPageRects = rectBuffer;
                inputs.PageTable = tableTexture;
                inputs.PageFlags = flagTexture;
                inputs.StaticSeparate = true;
                Run(raster, inputs);

                var slices = new[] { pool.Read(0), pool.Read(1) };
                int written = 0, wrong = 0, disturbed = 0, checkedTexels = 0;
                for (int s = 0; s < 2; s++)
                    for (int y = 0; y < pages; y++)
                        for (int x = 0; x < pages; x++)
                        {
                            int kind = (x + y * 2) % 4;
                            bool drawn = x <= rectMaxX && (dynamicCaster ? s == 0 && kind == 0 : s == 1 && kind == 2);
                            for (int v = 0; v < 128; v++)
                                for (int u = 0; u < 128; u++)
                                {
                                    int source = (y * 128 + v) * size + x * 128 + u;
                                    uint got = slices[s][(physical[x, y].y * 128 + v) * size + physical[x, y].x * 128 + u];
                                    if (!drawn)
                                    {
                                        if (got != sentinel) disturbed++;
                                        continue;
                                    }
                                    checkedTexels++;
                                    float want = reference.Depth[source];
                                    if (want > 0) written++;
                                    bool ok = want > 0
                                        ? got != sentinel && Mathf.Abs(AsFloat(got) - want) <= 1e-6f + reference.Snapping(source)
                                        : got == sentinel;
                                    if (!ok && !reference.OnEdge[source]) wrong++;
                                }
                        }
                string who = dynamicCaster ? "dynamic" : "static";
                string info = $"{who} caster: {written} texels drawn in uncached pages ({wrong} wrong), {disturbed} texels written elsewhere";
                CasterValidator.Require(written > 50000 && disturbed == 0 && wrong <= checkedTexels / 1000, info);
                CasterValidator.Note(info);
            }
            Gpu.Destroy(tableTexture);
            Gpu.Destroy(flagTexture);
        }

        const int AgesVsmH_MaxSinglePageMaps = 8192;

        // Matching by content: unchanged instances keep their caster.
        public static void SyncKeepsUnchangedCasters()
        {
            var terrain = Terrain();
            var quad = Quad();
            var a = Matrix4x4.Translate(new Vector3(0, 0, 0));
            var b = Matrix4x4.Translate(new Vector3(50, 0, 0));
            var c = Matrix4x4.Translate(new Vector3(100, 0, 0));
            using var scene = new ClusterScene((terrain, a), (quad, b), (terrain, c));
            var r = scene.Registry;
            CasterValidator.Require(r.Added == 3 && r.Casters.Count == 3, $"added {r.Added}");

            scene.Sync();
            CasterValidator.Require(r.Added == 3 && r.Updated == 0 && r.Removed == 0, "a still scene changed something");

            VGScene.UpdateInstance(scene.Handles[2], Matrix4x4.Translate(new Vector3(101, 0, 0)));
            scene.Sync();
            CasterValidator.Require(r.Added == 3 && r.Updated == 1 && r.Removed == 0,
                                    $"after a move: added {r.Added}, updated {r.Updated}, removed {r.Removed}");

            // Removing the first shifts the others' indices: they are rewritten, not moved.
            VGScene.RemoveInstance(scene.Handles[0]);
            scene.Handles.RemoveAt(0);
            scene.Sync();
            CasterValidator.Require(r.Added == 3 && r.Updated == 1 && r.Removed == 1 && r.Casters.Count == 2,
                                    $"after a removal: added {r.Added}, updated {r.Updated}, removed {r.Removed}");
            foreach (var caster in r.Casters.Values)
                unsafe
                {
                    var record = caster.Records[0];
                    CasterValidator.Require(record.user[0] < (uint)VGScene.InstanceCount, "stale VG index");
                    float x = VGScene.Instances[(int)record.user[0]].localToWorld0.w;
                    CasterValidator.Require(Mathf.Approximately(record.local_to_world[3], x), "record points at the wrong instance");
                }
            CasterValidator.Note("add, still, move and remove produce the matching registry calls");
        }
    }
}
