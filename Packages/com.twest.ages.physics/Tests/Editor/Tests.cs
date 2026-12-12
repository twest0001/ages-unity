// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Physics.Demo;
using Ages.Physics.EditorTools;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Physics
{
    /// <summary>
    /// Batch validators: -executeMethod Ages.Physics.Tests.Validate&lt;Name&gt; (or
    /// ValidateAll). Each prints AGES-PASS &lt;name&gt; or AGES-FAIL &lt;name&gt;.
    /// </summary>
    public static unsafe partial class Tests
    {
        const float Dt = 1f / 60f;

        // ---- harness -----------------------------------------------------------

        sealed class Failure : Exception
        {
            public Failure(string message) : base(message) { }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new Failure(message);
        }

        static bool Check(string name, Func<string> body)
        {
            try
            {
                string detail = body();
                Debug.Log($"AGES-PASS {name}: {detail}");
                return true;
            }
            catch (Exception e)
            {
                Debug.Log($"AGES-FAIL {name}: {e.Message}");
                if (!(e is Failure)) Debug.LogException(e);
                return false;
            }
            finally
            {
                AgesPhysicsWorld.TeardownAll();
                UnityEngine.Physics.simulationMode = SimulationMode.FixedUpdate;
            }
        }

        static void Exit(bool ok)
        {
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        static AgesPhysicsDemo Scene(AgesDemoScenario scenario, Action<AgesPhysicsDemo> setup = null)
        {
            AgesPhysicsWorld.TeardownAll();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var demo = PhysicsSampleScenes.Populate(scenario);
            setup?.Invoke(demo);
            demo.Build();
            return demo;
        }

        static void Step(AgesPhysicsDemo demo, float seconds, Action afterStep = null)
        {
            bool unity = demo.scenario == AgesDemoScenario.Coexistence;
            if (unity) UnityEngine.Physics.simulationMode = SimulationMode.Script;
            int steps = Mathf.RoundToInt(seconds / Dt);
            for (int i = 0; i < steps; i++)
            {
                demo.Tick(Dt);
                if (unity) UnityEngine.Physics.Simulate(Dt);
                demo.World.Simulate(Dt);
                afterStep?.Invoke();
            }
        }

        static AgesPhysBodyState State(AgesBody body)
        {
            Require(body.TryGetState(out var state), $"{body.name} has no state");
            return state;
        }

        static float Speed(AgesBody body) => State(body).linear_velocity.ToUnity().magnitude;

        // ---- validators --------------------------------------------------------

        public static void ValidateLoad() => Exit(Load());
        public static void ValidateStacking() => Exit(Stacking() & Strike());
        public static void ValidatePile() => Exit(Pile());
        public static void ValidateJoints() => Exit(JointsCheck());
        public static void ValidateQueries() => Exit(Queries());
        public static void ValidateImport() => Exit(Import());
        public static void ValidateMirror() => Exit(Mirror());
        public static void ValidateHotSwap() => Exit(HotSwapCheck());
        public static void ValidateConvert() => Exit(Convert());
        public static void ValidateEditor() => Exit(EditorChecks());

        public static void ValidateAll()
        {
            bool ok = true;
            foreach (var check in new Func<bool>[] { Load, Stacking, Strike, Pile, JointsCheck, Queries, Import, Mirror, HotSwapCheck, Convert, EditorChecks })
                ok &= check();
            Debug.Log(ok ? "AGES-PASS phys.all" : "AGES-FAIL phys.all");
            Exit(ok);
        }

        /// <summary>
        /// ValidateAll, then the package's sample scenes are written again and, when
        /// $AGES_VIDEO_ONLY names scenarios, their video frames, and with $AGES_PLAYMODE=1
        /// the Play-mode check (then run without -quit): one editor run for all of it.
        /// </summary>
        public static void ValidateAllAndWriteSamples()
        {
            bool ok = true;
            foreach (var check in new Func<bool>[] { Load, Stacking, Strike, Pile, JointsCheck, Queries, Import, Mirror, HotSwapCheck, Convert, EditorChecks })
                ok &= check();
            ok &= Check("phys.samples", () =>
            {
                PhysicsSampleScenes.WriteSampleScenes();
                return "six sample scenes written";
            });
            if (ok && !string.IsNullOrEmpty(Environment.GetEnvironmentVariable("AGES_VIDEO_ONLY"))) ok &= Videos();
            Debug.Log(ok ? "AGES-PASS phys.all" : "AGES-FAIL phys.all");
            // The Play-mode check is asynchronous and exits the editor itself.
            if (Environment.GetEnvironmentVariable("AGES_PLAYMODE") == "1")
            {
                SessionState.SetBool(FailedKey, !ok);
                ValidatePlayMode();
            }
            else Exit(ok);
        }

        static bool Load() => Check("phys.load", () =>
        {
            PhysSystem.Open();
            Require(PhysSystem.IsAttached, "the library did not load");
            const ulong wanted = AgesPluginH.AGES_CAP_STATE_SAVE | AgesPluginH.AGES_CAP_BATCH_JOBS |
                                 AgesPluginH.AGES_CAP_HOST_PARALLEL | AgesPluginH.AGES_CAP_DEBUG_SNAPSHOT;
            ulong caps = PhysSystem.Handle.Desc->capabilities;
            Require((caps & wanted) == wanted, $"capabilities 0x{caps:x} lack 0x{wanted & ~caps:x}");
            string output = Ages.EditorTools.BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check", Ages.SystemPaths.ProjectRoot, out int code);
            Require(code == 0, "generated bindings are stale: " + output.Trim());
            return $"build {PhysSystem.Handle.BuildId}, capabilities 0x{caps:x}, bindings current";
        });

        static bool Stacking() => Check("phys.stacking", () =>
        {
            var demo = Scene(AgesDemoScenario.Stacking, d => d.ballAt = 0);
            var tower = demo.Bodies.Where(b => b.name.StartsWith("Tower")).ToList();
            var start = tower.Select(b => b.transform.position).ToList();
            Step(demo, 10);
            float drift = 0;
            for (int i = 0; i < tower.Count; i++) drift = Mathf.Max(drift, Vector3.Distance(start[i], tower[i].transform.position));
            Require(drift < 0.1f, $"tower moved {drift:F3} m");
            var stats = demo.World.Stats();
            var awake = demo.Bodies.Where(b => b.Type == AgesBodyType.Dynamic && !b.IsSleeping()).ToList();
            Require(stats.bodies_awake == 0, $"{stats.bodies_awake} of {stats.bodies_dynamic} bodies still awake after 10 s " +
                    $"(fastest {(awake.Count > 0 ? awake.Max(Speed) : 0):F4} m/s: {string.Join(", ", awake.Take(4).Select(b => b.name))})");
            return $"{stats.bodies_dynamic} bodies asleep, tower drift {drift * 1000:F1} mm";
        });

        /// <summary>The thrown balls wake the sleeping stacks and bring both down.</summary>
        static bool Strike() => Check("phys.strike", () =>
        {
            var demo = Scene(AgesDemoScenario.Stacking);
            var boxes = demo.Bodies.Where(b => b.Type == AgesBodyType.Dynamic).ToList();
            var start = boxes.Select(b => b.transform.position).ToList();
            Step(demo, demo.ballAt - 0.1f);
            Require(boxes.All(b => b.IsSleeping()), "the stacks were not asleep before the first throw");
            Step(demo, 9);
            int tower = 0, pyramid = 0;
            for (int i = 0; i < boxes.Count; i++)
            {
                if (Vector3.Distance(start[i], boxes[i].transform.position) < 0.5f) continue;
                if (boxes[i].name.StartsWith("Tower")) tower++;
                else pyramid++;
            }
            float top = boxes.Where(b => b.name.StartsWith("Tower")).Max(b => b.transform.position.y);
            Require(tower >= 8 && pyramid >= 20 && top < 5, $"moved {tower}/12 tower and {pyramid}/36 pyramid boxes, tower top {top:F1} m");
            return $"both stacks woke and fell: {tower}/12 tower and {pyramid}/36 pyramid boxes moved, tower top now {top:F1} m";
        });

        static bool Pile() => Check("phys.pile", () =>
        {
            var demo = Scene(AgesDemoScenario.Pile);
            Require(demo.Bodies.Count == 1000, $"{demo.Bodies.Count} bodies");
            double total = 0, worst = 0, library = 0;
            uint parallel = 0;
            int steps = 0;
            Step(demo, 10, () =>
            {
                var s = demo.World.Stats();
                total += demo.World.LastStepMilliseconds;
                library += s.time_total_ns / 1e6;
                worst = Math.Max(worst, demo.World.LastStepMilliseconds);
                parallel += s.parallel_calls;
                steps++;
            });
            float lowest = demo.Bodies.Min(b => b.transform.position.y);
            Require(lowest > -0.5f, $"a body fell through the terrain (y {lowest:F2})");
            float outside = demo.Bodies.Count(b => Mathf.Abs(b.transform.position.x) > 24 || Mathf.Abs(b.transform.position.z) > 24);
            Require(outside == 0, $"{outside} bodies left the terrain");
            var end = demo.World.Stats();
            string mode = parallel == 0 ? "serial: the host offers no parallel_for yet" : "fan-out";
            double mean = total / steps;
            // DESIGN M4: 1,000 bodies at 60 Hz is the requirement. The 4 ms target with the
            // frame fan-out (Track D brief) is not met yet and only warns, as the other
            // systems' speed targets do; see DESIGN "As built".
            Require(mean < 1000.0 / 60, $"mean step {mean:F2} ms is over the 60 Hz budget");
            if (parallel != 0 && mean >= 4)
                Debug.Log($"WARNING: phys.pile mean step {mean:F2} ms with the fan-out is over the 4 ms target");
            return $"mean step {mean:F2} ms (library {library / steps:F2} ms, worst {worst:F2} ms, {mode}), " +
                   $"{end.contact_points} contact points, {end.bodies_awake} awake at 10 s";
        });

        static Vector3 JointAnchor(AgesJoint j) => j.transform.TransformPoint(j.anchor);

        static bool JointsCheck() => Check("phys.joints", () =>
        {
            var demo = Scene(AgesDemoScenario.Joints);
            Require(demo.Chain.Count == 12, "no chain");
            const float link = 0.5f;
            var top = new Vector3(-9, 8, 0);
            float worstStretch = 0, stretch = 0, maxHinge = 0, slideMin = 0, slideMax = 0;
            var slideStart = demo.Slider.transform.position.x;
            bool brokeEarly = false;
            Action sample = () =>
            {
                // Gaps between each link's anchor and the end of the link above it.
                float gaps = 0;
                var end = top;
                foreach (var body in demo.Chain)
                {
                    var joint = body.GetComponent<AgesJoint>();
                    gaps += Vector3.Distance(end, JointAnchor(joint));
                    end = body.transform.TransformPoint(new Vector3(0.5f / 0.9f, 0, 0));
                }
                stretch = gaps / (12 * link);
                worstStretch = Mathf.Max(worstStretch, stretch);
                var right = demo.LimitHinge.transform.right;
                maxHinge = Mathf.Max(maxHinge, Mathf.Abs(Mathf.Atan2(right.y, right.x) * Mathf.Rad2Deg));
                float x = demo.Slider.transform.position.x - slideStart;
                slideMin = Mathf.Min(slideMin, x);
                slideMax = Mathf.Max(slideMax, x);
                if (demo.Time < 2.9f && demo.Breakable.IsBroken) brokeEarly = true;
            };
            Step(demo, 8, sample);
            var arm = demo.LimitHinge.transform.right;
            float hinge = Mathf.Abs(Mathf.Atan2(arm.y, arm.x) * Mathf.Rad2Deg);
            float motor = Mathf.Abs(State(demo.MotorHinge.Body).angular_velocity.ToUnity().z);
            string report = $"chain stretch {stretch * 100:F3}% at rest, {worstStretch * 100:F3}% worst; hinge {hinge:F2} deg " +
                            $"(peak {maxHinge:F2}); motor {motor:F3} rad/s; slider {slideMin:F2}..{slideMax:F2} m";
            Require(stretch <= 0.005f, "chain stretched: " + report);
            Require(Mathf.Abs(hinge - 45) <= 1 && maxHinge <= 48, "hinge limit: " + report);
            Require(Mathf.Abs(motor - 3) <= 0.15f, "motor: " + report);
            Require(slideMax - slideMin > 2 && slideMax <= 2.05f && slideMin >= -2.05f, "slider: " + report);
            Require(!brokeEarly, "the breakable joint broke under its own shelf");
            Require(demo.Breakable.IsBroken, "the breakable joint held the dropped weight");
            return report + "; shelf joint broke under the weight";
        });

        static bool Queries() => Check("phys.queries", () =>
        {
            var demo = Scene(AgesDemoScenario.Queries);
            Step(demo, 1);
            var world = demo.World;
            int expected = 0;
            foreach (var body in demo.Bodies)
            {
                if (!body.name.StartsWith("Target")) continue;
                var p = body.transform.position;
                Require(AgesPhysics.Raycast(new Vector3(p.x, 20, p.z), Vector3.down, out var hit, 40, default, world), $"no hit above {body.name}");
                Require(hit.body == body, $"ray above {body.name} hit {(hit.component != null ? hit.component.name : "nothing")}");
                expected++;
            }

            const int count = 10000;
            var random = new System.Random(7);
            float Next(float a, float b) => a + (float)random.NextDouble() * (b - a);
            var queries = new NativeArray<AgesPhysQuery>(count, Allocator.TempJob);
            var hits = new NativeArray<AgesPhysHit>(count, Allocator.TempJob);
            var counts = new NativeArray<uint>(count, Allocator.TempJob);
            try
            {
                var origins = new Vector3[count];
                var directions = new Vector3[count];
                for (int i = 0; i < count; i++)
                {
                    origins[i] = new Vector3(Next(-14, 14), Next(0.2f, 6), Next(-14, 14));
                    directions[i] = new Vector3(Next(-1, 1), Next(-0.5f, 0.2f), Next(-1, 1)).normalized;
                    queries[i] = AgesQuery.Ray(origins[i], directions[i], 30);
                }
                var clock = System.Diagnostics.Stopwatch.StartNew();
                AgesPhysics.RaycastBatch(queries, hits, counts, 1, world).Complete();
                double batched = clock.Elapsed.TotalMilliseconds;
                clock.Restart();
                int hitCount = 0;
                for (int i = 0; i < count; i++)
                {
                    bool single = AgesPhysics.Raycast(origins[i], directions[i], out var one, 30, default, world);
                    Require(single == (counts[i] > 0), $"ray {i}: single {single}, batched {counts[i]}");
                    if (!single) continue;
                    hitCount++;
                    Require(AgesPhysics.Resolve(world, hits[i], out var other), $"ray {i}: batched hit does not resolve");
                    Require(other.component == one.component && Mathf.Abs(other.distance - one.distance) < 1e-5f,
                            $"ray {i}: single {one.component.name}@{one.distance}, batched {other.component.name}@{other.distance}");
                }
                double singles = clock.Elapsed.TotalMilliseconds;
                return $"{count} batched rays equal {count} single casts ({hitCount} hits), {expected} aimed rays on target; " +
                       $"batched {batched:F1} ms, singles {singles:F1} ms";
            }
            finally
            {
                queries.Dispose();
                hits.Dispose();
                counts.Dispose();
            }
        });

        static bool Import() => Check("phys.import", () =>
        {
            AgesPhysicsWorld.TeardownAll();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            const int res = 65;
            var data = new TerrainData { heightmapResolution = res };
            data.size = new Vector3(32, 5, 48);
            var heights = new float[res, res];
            for (int z = 0; z < res; z++)
                for (int x = 0; x < res; x++)
                    heights[z, x] = Mathf.PerlinNoise(x * 0.17f, z * 0.11f) * 0.8f + ((x * 7 + z * 13) % 11) * 0.015f;
            data.SetHeights(0, 0, heights);
            var go = new GameObject("Terrain");
            go.SetActive(false);
            go.transform.position = new Vector3(-16, 1, -24);
            go.AddComponent<AgesTerrainCollider>().terrain = data;
            go.SetActive(true);
            var world = new GameObject("World").AddComponent<AgesPhysicsWorld>();
            world.Build();
            world.Flush();

            var random = new System.Random(3);
            float worst = 0;
            const int samples = 2000;
            for (int i = 0; i < samples; i++)
            {
                float u = 0.001f + (float)random.NextDouble() * 0.998f, v = 0.001f + (float)random.NextDouble() * 0.998f;
                var origin = go.transform.position + new Vector3(u * data.size.x, 20, v * data.size.z);
                Require(AgesPhysics.Raycast(origin, Vector3.down, out var hit, 40, default, world), $"no terrain under {u:F3},{v:F3}");
                float want = go.transform.position.y + data.GetInterpolatedHeight(u, v);
                worst = Mathf.Max(worst, Mathf.Abs(hit.point.y - want));
            }
            if (worst > 0.001f) Debug.Log("terrain triangulation: " + Triangulations(data, heights, go.transform.position, world));
            Require(worst <= 0.001f, $"height differs by {worst * 1000:F2} mm");

            var cube = GameObject.CreatePrimitive(PrimitiveType.Sphere).GetComponent<MeshFilter>().sharedMesh;
            var first = PhysCooker.CookConvex(cube, 0, false);
            var second = PhysCooker.CookConvex(cube, 0, false);
            Require(PhysCooker.HashBytes(first) == PhysCooker.HashBytes(second), "cooking a hull twice gave different bytes");
            Object.DestroyImmediate(data);
            return $"terrain within {worst * 1000:F3} mm of GetInterpolatedHeight over {samples} points; " +
                   $"hull cook repeatable ({first.Length} bytes)";
        });

        /// <summary>Which surface the library, PhysX and GetInterpolatedHeight each follow (diagnostic).</summary>
        static string Triangulations(TerrainData data, float[,] h, Vector3 at, AgesPhysicsWorld world)
        {
            var unity = new GameObject("PhysX terrain").AddComponent<TerrainCollider>();
            unity.terrainData = data;
            unity.transform.position = at + Vector3.right * 100;
            UnityEngine.Physics.SyncTransforms();
            var names = new[] { "diag00-11", "diag10-01", "bilinear" };
            var ours = new float[3];
            var theirs = new float[3];
            var physx = new float[3];
            int n = h.GetLength(0) - 1;
            var random = new System.Random(5);
            for (int i = 0; i < 500; i++)
            {
                float u = 0.001f + (float)random.NextDouble() * 0.998f, v = 0.001f + (float)random.NextDouble() * 0.998f;
                int x = (int)(u * n), z = (int)(v * n);
                float fx = u * n - x, fz = v * n - z;
                float a = h[z, x], b = h[z, x + 1], c = h[z + 1, x], d = h[z + 1, x + 1];
                var surface = new[]
                {
                    fx > fz ? a + (b - a) * fx + (d - b) * fz : a + (d - c) * fx + (c - a) * fz,
                    fx + fz < 1 ? a + (b - a) * fx + (c - a) * fz : d + (c - d) * (1 - fx) + (b - d) * (1 - fz),
                    Mathf.Lerp(Mathf.Lerp(a, b, fx), Mathf.Lerp(c, d, fx), fz),
                };
                var origin = at + new Vector3(u * data.size.x, 20, v * data.size.z);
                AgesPhysics.Raycast(origin, Vector3.down, out var hit, 40, default, world);
                unity.Raycast(new Ray(origin + Vector3.right * 100, Vector3.down), out var px, 40);
                float gih = data.GetInterpolatedHeight(u, v);
                for (int k = 0; k < 3; k++)
                {
                    float y = surface[k] * data.size.y;
                    ours[k] = Mathf.Max(ours[k], Mathf.Abs(hit.point.y - at.y - y));
                    theirs[k] = Mathf.Max(theirs[k], Mathf.Abs(gih - y));
                    physx[k] = Mathf.Max(physx[k], Mathf.Abs(px.point.y - at.y - y));
                }
            }
            Object.DestroyImmediate(unity.gameObject);
            return string.Join("; ", names.Select((name, k) =>
                $"{name}: library {ours[k] * 1000:F1} mm, GetInterpolatedHeight {theirs[k] * 1000:F1} mm, PhysX {physx[k] * 1000:F1} mm"));
        }

        static bool Mirror() => Check("phys.mirror", () =>
        {
            var demo = Scene(AgesDemoScenario.Coexistence, d => d.movePaddle = false);
            var mirror = demo.Mirror;
            Require(mirror != null && mirror.ShapeCount >= 11, $"mirrored {(mirror != null ? mirror.ShapeCount : 0)} shapes");
            Step(demo, 10);
            float lowest = float.MaxValue, fastestBox = 0;
            int moving = 0;
            foreach (var b in demo.Bodies)
            {
                lowest = Mathf.Min(lowest, b.transform.position.y);
                float speed = Speed(b);
                if (b.name.Contains("box")) fastestBox = Mathf.Max(fastestBox, speed);
                // Spheres may go on rolling along the ground; they must not be falling or bouncing.
                else if (Mathf.Abs(State(b).linear_velocity.y) > 0.05f) moving++;
            }
            var sunk = demo.Bodies.Where(b => b.transform.position.y <= 0.2f).ToList();
            Require(sunk.Count == 0, $"{sunk.Count} bodies below the mirrored ground, e.g. " +
                    string.Join(", ", sunk.Take(3).Select(b => $"{b.name} at {b.transform.position}")));
            Require(fastestBox < 0.1f && moving == 0, $"not at rest: fastest box {fastestBox:F3} m/s, {moving} spheres moving vertically");
            return $"{demo.Bodies.Count} AGES bodies at rest on {mirror.ShapeCount} mirrored shapes (lowest centre {lowest:F3} m)";
        });

        static bool HotSwapCheck() => Check("phys.hotswap", () =>
        {
            const float swapAt = 2f, total = 4f;
            List<Vector3[]> Run(bool swap)
            {
                var demo = Scene(AgesDemoScenario.HotSwap, d => d.swapAt = 0);
                var track = new List<Vector3[]>();
                Action record = () => track.Add(demo.Bodies.Select(b => b.transform.position).ToArray());
                Step(demo, swapAt, record);
                if (swap)
                {
                    uint generation = PhysSystem.Handle.Generation;
                    var result = Ages.HotSwap.Swap(PhysSystem.Name);
                    Require(result != null && result.Succeeded, "the swap failed");
                    Require(PhysSystem.Handle.Generation != generation, "the generation did not change");
                }
                Step(demo, total - swapAt, record);
                return track;
            }
            var reference = Run(false);
            var swapped = Run(true);
            float first = 0, worst = 0;
            int at = Mathf.RoundToInt(swapAt / Dt);
            for (int s = 0; s < reference.Count; s++)
                for (int i = 0; i < reference[s].Length; i++)
                {
                    float d = Vector3.Distance(reference[s][i], swapped[s][i]);
                    if (s == at) first = Mathf.Max(first, d);
                    worst = Mathf.Max(worst, d);
                }
            float before = 0;
            for (int s = 0; s < at; s++)
                for (int i = 0; i < reference[s].Length; i++) before = Mathf.Max(before, Vector3.Distance(reference[s][i], swapped[s][i]));
            Require(before == 0, $"the two runs already differ by {before * 1000:F3} mm before the swap (not deterministic)");
            Require(first < 0.001f, $"bodies jumped {first * 1000:F2} mm at the swap");
            return $"first step after the swap differs from an unswapped run by {first * 1000:F3} mm " +
                   $"(worst over {total - swapAt:F0} s: {worst * 1000:F3} mm, {reference[0].Length} bodies)";
        });

        static bool Convert() => Check("phys.convert", () =>
        {
            AgesPhysicsWorld.TeardownAll();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            const string folder = "Assets/AgesPhysicsConvertTemp";
            if (!AssetDatabase.IsValidFolder(folder)) AssetDatabase.CreateFolder("Assets", "AgesPhysicsConvertTemp");
            try
            {
                var source = Ragdoll();
                var prefab = PrefabUtility.SaveAsPrefabAsset(source, folder + "/Ragdoll.prefab");
                Object.DestroyImmediate(source);
                var instance = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                int rigidbodies = instance.GetComponentsInChildren<Rigidbody>().Length;
                int joints = instance.GetComponentsInChildren<Joint>().Length;

                Undo.IncrementCurrentGroup();
                var report = PhysicsConvert.Run(new[] { instance }, true);
                Require(report.bodies == rigidbodies && report.joints == joints && report.colliders == rigidbodies && report.skipped.Count == 0,
                        $"converted {report}; expected {rigidbodies} bodies and colliders, {joints} joints");
                Require(instance.GetComponentsInChildren<UnityEngine.Collider>().All(c => !c.enabled), "a PhysX collider is still enabled");

                var floor = new GameObject("Floor");
                floor.transform.position = new Vector3(0, -0.5f, 0);
                floor.AddComponent<AgesBoxCollider>().size = new Vector3(20, 1, 20);
                var world = new GameObject("World").AddComponent<AgesPhysicsWorld>();
                world.Build();
                for (int i = 0; i < 240; i++) world.Simulate(Dt);
                float gap = 0, fastest = 0, lowest = float.MaxValue;
                foreach (var j in instance.GetComponentsInChildren<AgesJoint>())
                {
                    j.ComputeFrames(out var child, out _);
                    var other = j.connectedBody.transform.TransformPoint(j.connectedAnchor);
                    gap = Mathf.Max(gap, Vector3.Distance(j.transform.TransformPoint(j.anchor), other));
                }
                foreach (var b in instance.GetComponentsInChildren<AgesBody>())
                {
                    fastest = Mathf.Max(fastest, Speed(b));
                    lowest = Mathf.Min(lowest, b.transform.position.y);
                }
                Require(lowest > 0 && lowest < 0.6f, $"ragdoll did not fall onto the floor (lowest {lowest:F2})");
                Require(gap < 0.02f && fastest < 3, $"joint gap {gap * 100:F1} cm, fastest part {fastest:F2} m/s");
                world.Teardown();

                Undo.PerformUndo();
                Require(instance.GetComponentsInChildren<AgesBody>().Length == 0 && instance.GetComponentsInChildren<AgesJoint>().Length == 0,
                        "Undo left AGES components behind");
                Require(instance.GetComponentsInChildren<UnityEngine.Collider>().All(c => c.enabled) &&
                        instance.GetComponentsInChildren<Rigidbody>().All(r => !r.isKinematic), "Undo did not restore PhysX");
                return $"{report}; simulates (joint gap {gap * 1000:F1} mm), one Undo restores the prefab instance";
            }
            finally { AssetDatabase.DeleteAsset(folder); }
        });

        /// <summary>A PhysX ragdoll using each joint type the converter maps, standing a little above y = 0.</summary>
        static GameObject Ragdoll()
        {
            var root = new GameObject("Ragdoll");
            GameObject Part<T>(string name, GameObject parent, Vector3 position) where T : UnityEngine.Collider
            {
                var go = new GameObject(name);
                go.transform.SetParent((parent != null ? parent : root).transform, false);
                go.transform.position = position;
                go.AddComponent<Rigidbody>().mass = 5;
                go.AddComponent<T>();
                return go;
            }
            J Link<J>(GameObject child, GameObject parent, Vector3 anchor, Vector3 axis) where J : Joint
            {
                var j = child.AddComponent<J>();
                j.connectedBody = parent.GetComponent<Rigidbody>();
                j.anchor = anchor;
                j.axis = axis;
                j.autoConfigureConnectedAnchor = false;
                j.connectedAnchor = parent.transform.InverseTransformPoint(child.transform.TransformPoint(anchor));
                return j;
            }
            var pelvis = Part<BoxCollider>("Pelvis", null, new Vector3(0, 1.1f, 0));
            pelvis.GetComponent<BoxCollider>().size = new Vector3(0.35f, 0.2f, 0.2f);
            var spine = Part<BoxCollider>("Spine", pelvis, new Vector3(0, 1.4f, 0));
            spine.GetComponent<BoxCollider>().size = new Vector3(0.38f, 0.36f, 0.2f);
            Link<CharacterJoint>(spine, pelvis, new Vector3(0, -0.2f, 0), Vector3.right);
            var head = Part<SphereCollider>("Head", spine, new Vector3(0, 1.75f, 0));
            head.GetComponent<SphereCollider>().radius = 0.13f;
            Link<CharacterJoint>(head, spine, new Vector3(0, -0.15f, 0), Vector3.right);
            foreach (float side in new[] { -1f, 1f })
            {
                string s = side < 0 ? "Left " : "Right ";
                var thigh = Part<CapsuleCollider>(s + "thigh", pelvis, new Vector3(side * 0.12f, 0.8f, 0));
                var shin = Part<CapsuleCollider>(s + "shin", thigh, new Vector3(side * 0.12f, 0.35f, 0));
                foreach (var leg in new[] { thigh, shin })
                {
                    var c = leg.GetComponent<CapsuleCollider>();
                    c.radius = 0.08f;
                    c.height = 0.42f;
                }
                Link<CharacterJoint>(thigh, pelvis, new Vector3(0, 0.22f, 0), Vector3.right);
                var knee = Link<HingeJoint>(shin, thigh, new Vector3(0, 0.22f, 0), Vector3.right);
                knee.useLimits = true;
                knee.limits = new JointLimits { min = 0, max = 110 };
                var arm = Part<CapsuleCollider>(s + "arm", spine, new Vector3(side * 0.45f, 1.5f, 0));
                var capsule = arm.GetComponent<CapsuleCollider>();
                capsule.direction = 0;
                capsule.radius = 0.06f;
                capsule.height = 0.45f;
                var shoulder = Link<ConfigurableJoint>(arm, spine, new Vector3(-side * 0.23f, 0, 0), Vector3.forward);
                shoulder.xMotion = shoulder.yMotion = shoulder.zMotion = ConfigurableJointMotion.Locked;
                shoulder.angularXMotion = shoulder.angularYMotion = shoulder.angularZMotion = ConfigurableJointMotion.Limited;
                shoulder.lowAngularXLimit = new SoftJointLimit { limit = -80 };
                shoulder.highAngularXLimit = new SoftJointLimit { limit = 80 };
                shoulder.angularYLimit = shoulder.angularZLimit = new SoftJointLimit { limit = 60 };
                var hand = Part<SphereCollider>(s + "hand", arm, new Vector3(side * 0.74f, 1.5f, 0));
                hand.GetComponent<SphereCollider>().radius = 0.07f;
                Link<FixedJoint>(hand, arm, new Vector3(-side * 0.07f, 0, 0), Vector3.right);
            }
            return root;
        }

        // ---- editor checks ------------------------------------------------------

        static bool EditorChecks()
        {
            bool ok = AgesEditorAudit.Print("com.twest.ages.physics");
            try { ok &= AgesWindowCapture.OpenEachWindow(); }
            catch (Exception e)
            {
                Debug.Log("AGES-FAIL editor.windows: " + e.Message);
                ok = false;
            }
            ok &= Check("editor.inspectors", Inspectors);
            return ok;
        }

        /// <summary>Builds every physics inspector and undoes and redoes one edit in each.</summary>
        static string Inspectors()
        {
            AgesPhysicsWorld.TeardownAll();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Object New<T>() where T : Component => new GameObject(typeof(T).Name).AddComponent<T>();
            var cases = new (Object target, string property)[]
            {
                (New<AgesPhysicsWorld>(), "substeps"),
                (New<AgesBody>(), "mass"),
                (New<AgesBoxCollider>(), "size"),
                (New<AgesSphereCollider>(), "radius"),
                (New<AgesCapsuleCollider>(), "height"),
                (New<AgesConvexCollider>(), "margin"),
                (New<AgesMeshCollider>(), "isTrigger"),
                (New<AgesTerrainCollider>(), "isTrigger"),
                (New<AgesSurface>(), "noStepUp"),
                (New<AgesJoint>(), "breakForce"),
                (New<AgesPhysXMirror>(), "followKinematics"),
                (New<AgesPhysicsDemo>(), "bodyCount"),
                (ScriptableObject.CreateInstance<AgesPhysicsMaterial>(), "friction"),
                (ScriptableObject.CreateInstance<AgesCollisionSettings>(), "channelNames.Array.data[0]"),
                (ScriptableObject.CreateInstance<AgesGeometryAsset>(), "margin"),
            };
            foreach (var (target, path) in cases)
            {
                var editor = UnityEditor.Editor.CreateEditor(target);
                var gui = editor.CreateInspectorGUI();
                Require(gui != null && gui.childCount > 0, $"{target.GetType().Name} inspector is empty");
                var so = new SerializedObject(target);
                var p = so.FindProperty(path);
                Require(p != null, $"{target.GetType().Name}.{path} missing");
                var before = p.boxedValue;
                Undo.IncrementCurrentGroup();
                switch (before)
                {
                    case float f: p.floatValue = f + 0.25f; break;
                    case int i: p.intValue = i + 1; break;
                    case bool b: p.boolValue = !b; break;
                    case string s: p.stringValue = s + "x"; break;
                    case Vector3 v: p.vector3Value = v + Vector3.one; break;
                    default: p.intValue += 1; break;
                }
                so.ApplyModifiedProperties();
                Undo.FlushUndoRecordObjects();
                object after = new SerializedObject(target).FindProperty(path).boxedValue;
                Undo.PerformUndo();
                Require(Equals(new SerializedObject(target).FindProperty(path).boxedValue, before), $"{target.GetType().Name}.{path} did not undo");
                Undo.PerformRedo();
                Require(Equals(new SerializedObject(target).FindProperty(path).boxedValue, after), $"{target.GetType().Name}.{path} did not redo");
                Object.DestroyImmediate(editor);
            }
            return $"{cases.Length} inspectors build, edits undo and redo";
        }
    }
}
