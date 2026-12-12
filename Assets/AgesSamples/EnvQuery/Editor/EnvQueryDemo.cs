// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Envq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.TestTools.TestRunner.Api;
using UnityEngine;
using UnityEngine.AI;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.EnvQueries
{
    /// <summary>
    /// The batch acceptance run (binding layout, scenarios, EditMode tests) and the
    /// approval video's frames:
    ///   -executeMethod Ages.Samples.EnvQueries.EnvQueryDemo.Acceptance -videoDir &lt;dir&gt; (no -quit)
    /// A blue agent picks spots from a query while a red target walks a loop. Every
    /// item the query made is drawn: colour by score, small grey when filtered out,
    /// a cyan pin on the winner. First half: cover from the target. Second half:
    /// a spot near the target, in sight of it and preferably behind it.
    /// </summary>
    public static class EnvQueryDemo
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 32, QueryEvery = 3;
        const float TargetSpeed = 3.2f, AgentSpeed = 5.5f;

        public static void Acceptance()
        {
            int failed = 0;
            try
            {
                var args = Environment.GetCommandLineArgs();
                int at = Array.IndexOf(args, "-videoDir");
                if (at < 0) throw new ArgumentException("-videoDir <dir> is required");

                var layout = Ages.EditorTools.BindingLayoutCheck.Check();
                bool bound = layout.Problems.Count == 0 && layout.Structs > 0;
                if (!bound) failed++;
                Debug.Log($"AGES-{(bound ? "PASS" : "FAIL")} envq-bindings-layout | {layout.Headers} headers, {layout.Structs} structs, " +
                          $"{layout.Fields} fields {string.Join(" / ", layout.Problems)}");

                failed += EnvQueryChecks.RunAll();
                failed += RunTests();
                failed += Render(args[at + 1]);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                failed++;
            }
            Debug.Log($"AGES-INFO envq acceptance done, {failed} failed");
            EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        sealed class Results : ICallbacks
        {
            public int passed, failed;
            public void RunStarted(ITestAdaptor tests) { }
            public void TestStarted(ITestAdaptor test) { }
            public void TestFinished(ITestResultAdaptor r)
            {
                if (!r.HasChildren && r.TestStatus == TestStatus.Failed) Debug.Log($"AGES-FAIL envq-test {r.Name} | {r.Message}");
            }
            public void RunFinished(ITestResultAdaptor r) { passed = r.PassCount; failed = r.FailCount; }
        }

        static int RunTests()
        {
            var api = ScriptableObject.CreateInstance<TestRunnerApi>();
            var results = new Results();
            api.RegisterCallbacks(results);
            var filter = new Filter { testMode = TestMode.EditMode, assemblyNames = new[] { "Ages.Envq.Tests.Editor" } };
            api.Execute(new ExecutionSettings(filter) { runSynchronously = true });
            api.UnregisterCallbacks(results);
            bool ok = results.failed == 0 && results.passed > 0;
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} envq-editmode-tests | {results.passed} passed, {results.failed} failed");
            return ok ? 0 : 1;
        }

        // ---- demo -------------------------------------------------------------

        static readonly Vector3[] Loop =
        {
            new Vector3(0, 0, 11), new Vector3(11, 0, 7), new Vector3(12, 0, -7), new Vector3(2, 0, -12),
            new Vector3(-12, 0, -9), new Vector3(-13, 0, 6),
        };

        // A closed Catmull-Rom spline through the waypoints.
        static Vector3 OnLoop(float t)
        {
            int n = Loop.Length, i = Mathf.FloorToInt(t) % n;
            float f = t - Mathf.Floor(t);
            Vector3 a = Loop[(i + n - 1) % n], b = Loop[i], c = Loop[(i + 1) % n], d = Loop[(i + 2) % n];
            return 0.5f * (2f * b + (c - a) * f + (2f * a - 5f * b + 4f * c - d) * f * f + (3f * b - a - 3f * c + d) * f * f * f);
        }

        static AgesEnvQuery Approach(AgesQueryContext target)
        {
            var donut = new DonutGenerator
            {
                center = EnvqContext.Named(target),
                innerRadius = 3.5f,
                outerRadius = 8f,
                numberOfRings = 4f,
                pointsPerRing = 28f,
                projection = EnvqTraceData.Projection(),
            };
            var inSight = new TraceTest
            {
                purpose = EnvqTestPurpose.Filter,
                context = EnvqContext.Named(target),
                itemHeightOffset = 1f,
                contextHeightOffset = 1.5f,
                boolValue = false,
            };
            var near = new DistanceTest { purpose = EnvqTestPurpose.Score, scoringEquation = EnvqScoreEquation.InverseLinear, scoringFactor = 0.6f };
            var behind = new DotTest
            {
                purpose = EnvqTestPurpose.Score,
                lineA = new EnvqDirection { mode = EnvqDirectionMode.Rotation, rotation = EnvqContext.Named(target) },
                lineB = new EnvqDirection { mode = EnvqDirectionMode.TwoPoints, from = EnvqContext.Named(target), to = EnvqContext.Item },
                scoringFactor = -1f,
            };
            var q = ScriptableObject.CreateInstance<AgesEnvQuery>();
            q.name = "Demo Approach";
            q.options.Add(new EnvqOption("Behind the target", donut, inSight, near, behind));
            return q;
        }

        // Cover over a fixed grid of the whole arena, so that the hidden side of
        // every wall shows and moves with the target.
        static AgesEnvQuery Cover(AgesQueryContext target, AgesQueryContext home)
        {
            var grid = new SimpleGridGenerator
            {
                generateAround = EnvqContext.Named(home),
                gridHalfSize = 14f,
                spaceBetween = 1.75f,
            };
            var hidden = new TraceTest
            {
                purpose = EnvqTestPurpose.Filter,
                context = EnvqContext.Named(target),
                itemHeightOffset = 1f,
                contextHeightOffset = 1.5f,
            };
            var near = new DistanceTest { purpose = EnvqTestPurpose.Score, scoringEquation = EnvqScoreEquation.InverseLinear };
            var away = new DistanceTest { purpose = EnvqTestPurpose.Score, distanceTo = EnvqContext.Named(target), scoringFactor = 0.4f };
            var q = ScriptableObject.CreateInstance<AgesEnvQuery>();
            q.name = "Demo Cover";
            q.options.Add(new EnvqOption("Hidden from the target", grid, hidden, near, away));
            return q;
        }

        sealed class Markers
        {
            const int Steps = 12;
            readonly List<MeshRenderer> _pool = new List<MeshRenderer>();
            readonly Material[] _ramp = new Material[Steps];
            readonly Material _out;
            readonly Transform _root = new GameObject("Markers").transform;

            public Markers()
            {
                for (int i = 0; i < Steps; i++)
                {
                    float k = i / (Steps - 1f);
                    _ramp[i] = Paint(Color.HSVToRGB(k * 0.33f, 0.95f, 0.95f), true);
                }
                _out = Paint(new Color(0.12f, 0.12f, 0.14f), true);
            }

            public void Show(List<AgesQueryWorld.DebugItem> items)
            {
                float low = float.MaxValue, high = float.MinValue;
                foreach (var item in items)
                {
                    if (!item.valid) continue;
                    low = Mathf.Min(low, item.score);
                    high = Mathf.Max(high, item.score);
                }
                while (_pool.Count < items.Count)
                {
                    var go = Shape(PrimitiveType.Sphere, "Item", _root, _out);
                    go.shadowCastingMode = ShadowCastingMode.Off;
                    _pool.Add(go);
                }
                for (int i = 0; i < _pool.Count; i++)
                {
                    var r = _pool[i];
                    r.enabled = i < items.Count;
                    if (!r.enabled) continue;
                    var item = items[i];
                    float k = high > low ? (item.score - low) / (high - low) : 1f;
                    r.sharedMaterial = item.valid ? _ramp[Mathf.Clamp(Mathf.RoundToInt(k * (Steps - 1)), 0, Steps - 1)] : _out;
                    r.transform.position = item.position + Vector3.up * 0.2f;
                    r.transform.localScale = item.valid ? Vector3.one * (0.4f + 0.25f * k) : new Vector3(0.28f, 0.1f, 0.28f);
                }
            }
        }

        static Material Paint(Color colour, bool unlit = false)
        {
            var m = new Material(Shader.Find(unlit ? "Universal Render Pipeline/Unlit" : "Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", colour);
            if (!unlit) m.SetFloat("_Smoothness", 0.15f);
            return m;
        }

        static MeshRenderer Shape(PrimitiveType type, string name, Transform parent, Material material)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            var r = go.GetComponent<MeshRenderer>();
            r.sharedMaterial = material;
            return r;
        }

        static AgesQueryEntity Body(string name, Vector3 at, int team, Color colour)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            go.name = name;
            go.transform.position = at + Vector3.up;
            // Trace tests skip only the context and the item: without this the agent's
            // own body would count as cover.
            go.layer = LayerMask.NameToLayer("Ignore Raycast");
            go.GetComponent<MeshRenderer>().sharedMaterial = Paint(colour);
            var e = go.AddComponent<AgesQueryEntity>();
            e.team = team;
            e.RefreshColliders();
            // The nose shows which way the body faces.
            var nose = Shape(PrimitiveType.Cube, "Nose", go.transform, Paint(Color.white));
            nose.transform.localPosition = new Vector3(0, 0.45f, 0.5f);
            nose.transform.localScale = new Vector3(0.3f, 0.2f, 0.35f);
            return e;
        }

        static int Render(string dir)
        {
            Directory.CreateDirectory(dir);
            ShaderUtil.allowAsyncCompilation = false;
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects);

            var arena = new GameObject("Arena").AddComponent<SampleArena>();
            arena.Populate();
            arena.Build();
            var wall = Paint(new Color(0.55f, 0.6f, 0.68f));
            foreach (var r in arena.GetComponentsInChildren<MeshRenderer>()) r.sharedMaterial = wall;
            arena.transform.Find("Ground").GetComponent<MeshRenderer>().sharedMaterial = Paint(new Color(0.3f, 0.31f, 0.33f));

            var world = new GameObject("Query World").AddComponent<AgesQueryWorld>();
            world.stepAutomatically = false;
            world.itemBudget = 0;
            world.maxRounds = 64;
            world.navRequestsPerFrame = int.MaxValue;
            var agent = Body("Agent", new Vector3(0, 0, -2), 1, new Color(0.1f, 0.4f, 1f));
            var target = Body("Target", Loop[0], 2, new Color(0.9f, 0.1f, 0.1f));

            var markers = new Markers();
            var pin = new GameObject("Winner").transform;
            var cyan = Paint(new Color(0f, 1f, 1f), true);
            var stem = Shape(PrimitiveType.Cylinder, "Stem", pin, cyan);
            stem.transform.localPosition = new Vector3(0, 1.4f, 0);
            stem.transform.localScale = new Vector3(0.14f, 1.4f, 0.14f);
            var head = Shape(PrimitiveType.Sphere, "Head", pin, cyan);
            head.transform.localPosition = new Vector3(0, 2.9f, 0);
            head.transform.localScale = Vector3.one * 0.7f;
            var line = new GameObject("Path").AddComponent<LineRenderer>();
            line.sharedMaterial = cyan;
            line.widthMultiplier = 0.1f;

            var camera = Camera.main;
            camera.transform.position = new Vector3(0, 40, -29);
            camera.transform.LookAt(new Vector3(0, 0, -1));
            camera.fieldOfView = 42;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.07f, 0.08f, 0.1f);

            var context = SampleQueries.Context("Target");
            var home = SampleQueries.Context("Home");
            var cover = Cover(context, home);
            var approach = Approach(context);

            var texture = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var image = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var tests = new List<int>();
            var items = new List<AgesQueryWorld.DebugItem>();
            var path = new NavMeshPath();
            Vector3 goal = agent.transform.position - Vector3.up;
            float loop = 0f;
            int mismatches = 0, queries = 0, answered = 0, correct = 0, shown = 0, kept = 0;
            double queryMs = 0;
            const float dt = 1f / Fps;
            try
            {
                int frames = Seconds * Fps;
                // The first renders of a freshly opened scene come out dark.
                for (int i = 0; i < 3; i++) Capture(camera, texture, image, null);
                for (int f = 0; f < frames; f++)
                {
                    bool second = f >= frames / 2;
                    Vector3 before = OnLoop(loop);
                    float speed = Vector3.Distance(before, OnLoop(loop + 0.01f)) / 0.01f;
                    loop += TargetSpeed * dt / Mathf.Max(speed, 0.1f);
                    Vector3 at = OnLoop(loop);
                    target.transform.SetPositionAndRotation(at + Vector3.up, Quaternion.LookRotation(at - before));
                    Physics.SyncTransforms();
                    world.Step(dt);

                    if (f % QueryEvery == 0)
                    {
                        var request = new AgesQueryRequest(second ? approach : cover, agent, EnvqRunMode.AllMatching) { debug = true, seed = 1 }
                            .AddContext(context, target.transform)
                            .AddContext(home, Vector3.zero);
                        var clock = System.Diagnostics.Stopwatch.StartNew();
                        var handle = world.RunNow(request);
                        queryMs += clock.Elapsed.TotalMilliseconds;
                        queries++;
                        world.GetDebugItems(handle, tests, items);
                        markers.Show(items);
                        shown += items.Count;
                        foreach (var item in items) if (item.valid) kept++;
                        if (handle.Succeeded)
                        {
                            answered++;
                            Vector3 best = handle.Best.position;
                            if (EnvQueryChecks.Blocked(best + Vector3.up, target.transform.position + Vector3.up * 1.5f) != second) correct++;
                            else if (mismatches++ < 3) Debug.Log($"AGES-INFO envq-demo-mismatch | frame {f}, best {best}, target {target.transform.position}");
                            goal = best;
                            pin.position = best;
                        }
                        pin.gameObject.SetActive(handle.Succeeded);
                        if (handle.IsDone) handle.Release();
                        else handle.Abort();
                    }

                    Vector3 feet = agent.transform.position - Vector3.up;
                    if (NavMesh.SamplePosition(feet, out var from, 2f, NavMesh.AllAreas) &&
                        NavMesh.CalculatePath(from.position, goal, NavMesh.AllAreas, path) && path.corners.Length > 1)
                    {
                        var corners = path.corners;
                        float move = AgentSpeed * dt;
                        Vector3 here = feet;
                        for (int c = 1; c < corners.Length && move > 0f; c++)
                        {
                            Vector3 corner = new Vector3(corners[c].x, 0, corners[c].z);
                            float leg = Vector3.Distance(here, corner);
                            Vector3 next = Vector3.MoveTowards(here, corner, move);
                            move -= Mathf.Min(leg, move);
                            if ((next - here).sqrMagnitude > 1e-6f) agent.transform.rotation = Quaternion.LookRotation(next - here);
                            here = next;
                        }
                        agent.transform.position = here + Vector3.up;
                        line.positionCount = corners.Length;
                        for (int c = 0; c < corners.Length; c++) line.SetPosition(c, corners[c] + Vector3.up * 0.15f);
                    }
                    else line.positionCount = 0;

                    Capture(camera, texture, image, Path.Combine(dir, $"frame_{f:D5}.png"));
                }
            }
            finally
            {
                world.DestroyWorld();
                AgesHost.DrainLog();
                Object.DestroyImmediate(texture);
                Object.DestroyImmediate(image);
            }
            bool ok = answered > queries / 2 && correct >= answered * 0.95f;
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} envq-demo | {queries} queries, {answered} with a winner, {correct} winners confirmed by " +
                      $"an independent raycast, {shown / Mathf.Max(1, queries)} items a query ({kept / Mathf.Max(1, queries)} kept), " +
                      $"{queryMs / Mathf.Max(1, queries):0.00} ms a query with debug data");
            return ok ? 0 : 1;
        }

        static void Capture(Camera camera, RenderTexture texture, Texture2D image, string path)
        {
            var request = new RenderPipeline.StandardRequest { destination = texture };
            if (RenderPipeline.SupportsRenderRequest(camera, request)) RenderPipeline.SubmitRenderRequest(camera, request);
            else
            {
                camera.targetTexture = texture;
                camera.Render();
                camera.targetTexture = null;
            }
            if (path == null) return;
            var active = RenderTexture.active;
            RenderTexture.active = texture;
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = active;
            File.WriteAllBytes(path, image.EncodeToPNG());
        }
    }
}
