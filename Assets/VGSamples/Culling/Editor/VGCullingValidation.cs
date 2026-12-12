using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Debug = UnityEngine.Debug;

namespace VirtualGeometry.Culling
{
    /// <summary>Batch-mode readback check of VGGpuCulling (needs a GPU): -executeMethod VirtualGeometry.Culling.VGCullingValidation.Run</summary>
    public static class VGCullingValidation
    {
        const int Width = 1920, Height = 1080, Grid = 100;
        const float Spacing = 34f;

        struct Pose { public string name; public Vector3 position; public Vector3 target; public float near; }

        static readonly Pose[] Poses =
        {
            new Pose { name = "overview", position = new Vector3(-200, 220, -200), target = new Vector3(600, 0, 600), near = 0.3f },
            new Pose { name = "ground", position = new Vector3(1701, 3f, 1699), target = new Vector3(1900, 0, 1850), near = 4f },
            new Pose { name = "high", position = new Vector3(1700, 900, 900), target = new Vector3(1700, 0, 1700), near = 1f },
        };

        class Frame
        {
            public HashSet<ulong> Sw = new HashSet<ulong>(), Hw = new HashSet<ulong>();
            public uint[] Counters = new uint[VGConstants.CounterWordCount];
            public uint[] Args = new uint[VGConstants.ArgsWordCount];
            public int Duplicates;
            public HashSet<ulong> All { get { var a = new HashSet<ulong>(Sw); a.UnionWith(Hw); return a; } }
        }

        static bool s_Failed;
        static RenderTexture s_Target;

        static void Check(bool ok, string message)
        {
            if (!ok) s_Failed = true;
            Debug.Log($"{(ok ? "VG-PASS" : "VG-FAIL")} {message}");
        }

        public static void Run()
        {
            try { Validate(); }
            catch (System.Exception e) { Debug.LogException(e); Check(false, "validator threw " + e.Message); }
            finally
            {
                VGCullingDebug.WriteSyntheticDepth = false;
                VGCullingDebug.WallDeviceDepth = 0;
                VGCullingDebug.RepeatCount = 1;
            }
            VirtualGeometry.EditorTools.VGValidationExit.Exit("VGCullingValidation", s_Failed ? 1 : 0, true);
        }

        static void Validate()
        {
            s_Failed = false;
            ShaderUtil.allowAsyncCompilation = false;
            Debug.Log($"VG-INFO device {SystemInfo.graphicsDeviceName} ({SystemInfo.graphicsDeviceType})");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var feature = AssetDatabase.LoadAllAssetsAtPath("Assets/Settings/VG_URP_Renderer.asset").OfType<VirtualGeometryRendererFeature>().First();
            var settings = feature.settings;
            int savedCapacity = settings.maxVisibleClusters;
            bool savedStub = settings.forceStubCulling;
            bool savedOverflow = settings.handleListOverflow;
            settings.forceStubCulling = false;

            var mesh = VGStubMeshFactory.CreateTerrainDag(5);
            var handles = new List<int>(Grid * Grid);
            for (int z = 0; z < Grid; z++)
            for (int x = 0; x < Grid; x++)
                handles.Add(VGScene.AddInstance(mesh, Matrix4x4.Translate(new Vector3(x * Spacing, 0, z * Spacing))));
            s_Target = new RenderTexture(Width, Height, 24);
            s_Target.Create();
            VGCullingDebug.WriteSyntheticDepth = true;
            VGCullingDebug.WallDeviceDepth = 0;

            try
            {
                // 1 + 3: empty depth = nothing can be occlusion-rejected; the first frame also has no history.
                var camera = NewCamera();
                Frame full = null;
                foreach (var pose in Poses)
                {
                    Apply(camera, pose);
                    var expected = Reference(camera, settings);
                    var got = Render(camera);
                    var all = got.All;
                    Check(all.SetEquals(expected) && got.Duplicates == 0,
                        $"1 {pose.name}: GPU {all.Count} (SW {got.Sw.Count}, HW {got.Hw.Count}) vs CPU {expected.Count}, missing {expected.Except(all).Count()}, extra {all.Except(expected).Count()}, duplicates {got.Duplicates}");
                    CheckSplit(camera, settings, got, pose.name);
                    if (full == null) full = got;
                }

                // 2 + 3: wall over the left half at the median cluster depth.
                var pose0 = Poses[0];
                var wallCamera = NewCamera();
                Apply(wallCamera, pose0);
                var reference = Reference(wallCamera, settings);
                var vp = ViewProj(wallCamera);
                var rects = reference.ToDictionary(k => k, k => Project(vp, wallCamera.nearClipPlane, k));
                var depths = rects.Values.Select(r => r.nearest).OrderBy(d => d).ToArray();
                // Put the wall in a gap near the median: on a cluster's own depth, "behind" would be a rounding coin toss.
                int m = depths.Length / 2;
                while (m + 1 < depths.Length - 1 && depths[m + 1] - depths[m] <= depths[m] * 1e-4f) m++;
                float wall = 0.5f * (depths[m] + depths[m + 1]);
                VGCullingDebug.WallDeviceDepth = wall;

                var first = Render(wallCamera);
                Check(first.All.SetEquals(reference), $"3 first frame, no history: {first.All.Count} visible vs {reference.Count} without occlusion");

                var second = Render(wallCamera);
                var visible = second.All;
                var rejected = new HashSet<ulong>(reference.Except(visible));
                var behind = new HashSet<ulong>(rects.Where(p => !p.Value.crossesNear && p.Value.mx.x > 0 && p.Value.mn.x < Width && p.Value.mx.y > 0 && p.Value.mn.y < Height
                    && p.Value.mx.x <= Width / 2f && p.Value.nearest < wall).Select(p => p.Key));
                int hit = behind.Count(rejected.Contains), wrong = rejected.Count(k => !behind.Contains(k));
                Check(behind.Count > 0 && hit >= 0.9f * behind.Count && wrong == 0 && !visible.Except(reference).Any() && second.Duplicates == 0,
                    $"2 wall: rejected {hit}/{behind.Count} behind ({100f * hit / Mathf.Max(1, behind.Count):F1}%), {wrong} false rejections, visible {visible.Count} of {reference.Count}");

                // Disocclusion: wall gone, history still has it. Main rejects, Post must bring everything back.
                VGCullingDebug.WallDeviceDepth = 0;
                var third = Render(wallCamera);
                int post = (int)(third.Counters[VGConstants.CntSwRangeCount] + third.Counters[VGConstants.CntHwRangeCount]);
                Check(third.All.SetEquals(reference) && third.Duplicates == 0 && post > 0,
                    $"2b disocclusion: {third.All.Count} visible vs {reference.Count}, {post} recovered by Post");

                // 4: overflow with handling off: the last-resort clamp (VGScaleValidation tests growth and coarser LOD).
                settings.maxVisibleClusters = 1024;
                settings.handleListOverflow = false;
                var smallCamera = NewCamera();
                Apply(smallCamera, pose0);
                foreach (var wallDepth in new[] { 0f, wall, 0f })
                {
                    VGCullingDebug.WallDeviceDepth = wallDepth;
                    var f = Render(smallCamera);
                    var c = f.Counters;
                    bool clamped = c[VGConstants.CntSwTotal] <= 1024 && c[VGConstants.CntHwTotal] <= 1024
                        && c[VGConstants.CntSwRangeBase] + c[VGConstants.CntSwRangeCount] == c[VGConstants.CntSwTotal]
                        && c[VGConstants.CntHwRangeBase] + c[VGConstants.CntHwRangeCount] == c[VGConstants.CntHwTotal]
                        && c[VGConstants.CntSwTotal] == Mathf.Min(1024, full.Sw.Count) | wallDepth > 0;
                    Check(clamped && f.Duplicates == 0 && f.All.IsSubsetOf(reference),
                        $"4 overflow (capacity {VGCullingDebug.LastView.SwClusters.count}, wall {wallDepth > 0}): SW total {c[VGConstants.CntSwTotal]} of {full.Sw.Count} wanted, HW total {c[VGConstants.CntHwTotal]} of {full.Hw.Count} wanted");
                }
                settings.maxVisibleClusters = savedCapacity;
                settings.handleListOverflow = savedOverflow;

                // 5: cost of all cull + HZB passes = (frame with 41 repeats - frame with 1) / 40.
                foreach (var wallDepth in new[] { 0f, wall })
                {
                    VGCullingDebug.WallDeviceDepth = wallDepth;
                    Render(wallCamera); Render(wallCamera);
                    double one = Time(wallCamera, 1), many = Time(wallCamera, 41);
                    double ms = (many - one) / 40.0;
                    Check(ms <= 1.0, $"5 timing {Width}x{Height}, {VGScene.InstanceCount} instances x {mesh.clusters.Length} clusters, {(wallDepth > 0 ? "wall" : "all visible")}: {ms:F3} ms per frame (cull Main+Post, HZB x2)");
                }
            }
            finally
            {
                settings.maxVisibleClusters = savedCapacity;
                settings.forceStubCulling = savedStub;
                settings.handleListOverflow = savedOverflow;
                foreach (var h in handles) VGScene.RemoveInstance(h);
                s_Target.Release();
            }
        }

        static Camera NewCamera()
        {
            var camera = new GameObject("VG Culling Camera").AddComponent<Camera>();
            camera.enabled = false;
            camera.targetTexture = s_Target;
            camera.fieldOfView = 60;
            camera.farClipPlane = 6000;
            return camera;
        }

        static void Apply(Camera camera, Pose pose)
        {
            camera.nearClipPlane = pose.near;
            camera.transform.position = pose.position;
            camera.transform.LookAt(pose.target);
        }

        static void Submit(Camera camera) =>
            RenderPipeline.SubmitRenderRequest(camera, new UniversalRenderPipeline.SingleCameraRequest { destination = s_Target });

        static Frame Render(Camera camera)
        {
            VGCullingDebug.LastView = null;
            Submit(camera);
            var view = VGCullingDebug.LastView ?? throw new System.InvalidOperationException("the GPU culler did not run");
            var frame = new Frame();
            view.Counters.GetData(frame.Counters);
            view.Args.GetData(frame.Args);
            Read(view.SwClusters, (int)frame.Counters[VGConstants.CntSwTotal], frame.Sw, frame);
            Read(view.HwClusters, (int)frame.Counters[VGConstants.CntHwTotal], frame.Hw, frame);

            // Raster args must describe exactly the last phase's ranges.
            uint sw = frame.Counters[VGConstants.CntSwRangeCount], hw = frame.Counters[VGConstants.CntHwRangeCount];
            var expected = new uint[3];
            VGStubCulling.WriteDispatch2D(expected, 0, sw);
            bool args = frame.Args[0] == expected[0] && frame.Args[1] == expected[1] && frame.Args[2] == expected[2]
                && frame.Args[VGConstants.ArgsHwDraw] == 384 && frame.Args[VGConstants.ArgsHwDraw + 1] == hw;
            if (!args) Check(false, $"raster args do not match ranges (SW {sw}, HW {hw})");
            return frame;
        }

        static void Read(GraphicsBuffer buffer, int count, HashSet<ulong> into, Frame frame)
        {
            if (count == 0) return;
            var data = new VGVisibleCluster[count];
            buffer.GetData(data, 0, 0, count);
            foreach (var v in data)
                if (!into.Add((ulong)v.instanceIndex << 32 | v.clusterIndex)) frame.Duplicates++;
        }

        static HashSet<ulong> Reference(Camera camera, VGSettings settings)
        {
            VGScene.EnsureGpuData();
            using var view = new VGViewResources();
            view.Ensure(Width, Height, VGConstants.DefaultMaxVisibleClusters);
            var ctx = new VGFrameContext
            {
                Camera = camera, View = view, Settings = settings, Width = Width, Height = Height,
                CameraPositionWS = camera.transform.position, NearPlane = camera.nearClipPlane,
                LodScale = VGLodMath.LodScale(camera.projectionMatrix, Height),
            };
            new VGStubCulling().RecordCull(null, ctx, VGPhase.Main);
            var frame = new Frame();
            view.Counters.GetData(frame.Counters);
            Read(view.SwClusters, (int)frame.Counters[VGConstants.CntSwTotal], frame.Sw, frame);
            Read(view.HwClusters, (int)frame.Counters[VGConstants.CntHwTotal], frame.Hw, frame);
            return frame.All;
        }

        struct Rect2 { public Vector2 mn, mx; public float nearest; public bool crossesNear; }

        static Matrix4x4 ViewProj(Camera camera) => GL.GetGPUProjectionMatrix(camera.projectionMatrix, true) * camera.worldToCameraMatrix;

        static Rect2 Project(Matrix4x4 vp, float near, ulong key)
        {
            var inst = VGScene.Instances[(int)(key >> 32)];
            var c = VGScene.Clusters[(int)(uint)key];
            var r = new Rect2 { mn = Vector2.one * 1e30f, mx = Vector2.one * -1e30f };
            for (int k = 0; k < 8; k++)
            {
                var sign = new Vector3((k & 1) != 0 ? 1 : -1, (k & 2) != 0 ? 1 : -1, (k & 4) != 0 ? 1 : -1);
                // Instances are pure translations here.
                Vector3 p = VGLodMath.TransformPoint(inst, c.boundsCenter + Vector3.Scale(c.boundsExtents, sign));
                Vector4 clip = vp * new Vector4(p.x, p.y, p.z, 1);
                if (clip.w <= near) { r.crossesNear = true; continue; }
                var px = new Vector2((clip.x / clip.w * 0.5f + 0.5f) * Width, (clip.y / clip.w * -0.5f + 0.5f) * Height);
                r.mn = Vector2.Min(r.mn, px);
                r.mx = Vector2.Max(r.mx, px);
                r.nearest = Mathf.Max(r.nearest, clip.z / clip.w);
            }
            return r;
        }

        static void CheckSplit(Camera camera, VGSettings settings, Frame frame, string pose)
        {
            var vp = ViewProj(camera);
            int wrong = 0, crossing = 0;
            foreach (var hardware in new[] { false, true })
                foreach (var key in hardware ? frame.Hw : frame.Sw)
                {
                    var r = Project(vp, camera.nearClipPlane, key);
                    float extent = Mathf.Max(r.mx.x - r.mn.x, r.mx.y - r.mn.y);
                    if (r.crossesNear) { crossing++; if (!hardware) wrong++; }
                    else if (Mathf.Abs(extent - settings.swMaxExtentPx) > 0.1f && hardware != extent > settings.swMaxExtentPx) wrong++;
                }
            Check(wrong == 0, $"1 {pose}: SW/HW split, {wrong} clusters on the wrong path ({crossing} cross the near plane)");
        }

        static double Time(Camera camera, int repeats)
        {
            VGCullingDebug.RepeatCount = repeats;
            var counters = new uint[VGConstants.CounterWordCount];
            var samples = new List<double>();
            for (int i = 0; i < 6; i++)
            {
                var watch = Stopwatch.StartNew();
                Submit(camera);
                VGCullingDebug.LastView.Counters.GetData(counters); // waits for the GPU
                if (i > 0) samples.Add(watch.Elapsed.TotalMilliseconds);
            }
            VGCullingDebug.RepeatCount = 1;
            samples.Sort();
            return samples[samples.Count / 2];
        }
    }
}
