// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using Ages.EditorTools;
using Ages.Geometry.EditorTools;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Profiling;
using UnityEngine.Rendering;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Geometry.Samples
{
    /// <summary>
    /// Acceptance run for the geometry system (batch mode, no -quit):
    ///   -executeMethod Ages.Geometry.Samples.GeometryValidation.Run
    /// Edit-mode checks, then the demo scenes in Play mode (smoke, hot-swap, screenshots,
    /// video frames in Logs/ages_video), then window screenshots, which end the run.
    /// Logs AGES-PASS and AGES-FAIL lines.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class GeometryValidation
    {
        const string Package = "com.twest.ages.geom";
        const string PassKey = "Ages.Geom.Validation.Pass", FailKey = "Ages.Geom.Validation.Fail";
        const int Fps = 30;

        static string Root => SystemPaths.ProjectRoot;

        // ---- reporting -----------------------------------------------------

        static void Report(bool ok, string name, string detail)
        {
            string key = ok ? PassKey : FailKey;
            SessionState.SetInt(key, SessionState.GetInt(key, 0) + 1);
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} {name} | {detail}");
        }

        static void Section(string name, Action body)
        {
            try { body(); }
            catch (Exception e) { Report(false, name, "exception: " + e); }
            AgesHost.DrainLog();
        }

        static void Begin()
        {
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            Application.SetStackTraceLogType(LogType.Warning, StackTraceLogType.None);
            SessionState.SetInt(PassKey, 0);
            SessionState.SetInt(FailKey, 0);
        }

        static int Summary()
        {
            int fails = SessionState.GetInt(FailKey, 0);
            Debug.Log($"AGES-{(fails == 0 ? "PASS" : "FAIL")} summary | {SessionState.GetInt(PassKey, 0)} passed, {fails} failed");
            return fails;
        }

        // ---- entry points ----------------------------------------------------

        public static void Run()
        {
            s_Video = true;
            RunAll();
        }

        /// <summary>The same checks without writing video frames.</summary>
        public static void RunWithoutVideo()
        {
            s_Video = false;
            RunAll();
        }

        static void RunAll()
        {
            Begin();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Section("bindings", Bindings);
            Section("names-scan", NamesScan);
            Section("editor.audit", Audit);
            Section("native", Native);
            Section("round-trip", RoundTripCheck);
            Section("boolean-volume", BooleanVolumeCheck);
            Section("slice-cube", SliceCubeCheck);
            Section("raycast-agreement", RaycastAgreementCheck);
            Section("simplify-target", SimplifyTargetCheck);
            Section("no-gc-queries", NoGcQueriesCheck);
            Section("import-recipe", ImportRecipeCheck);
            Section("editor.inspectors", Inspectors);
            Section("editor.undo", UndoCheck);
            Section("mesh-report", MeshReportCheck);
            Section("editor.windows", () => Report(AgesWindowCapture.OpenEachWindow(), "editor.windows",
                                                   "every [AgesCapture] and [AgesTool] window opened, built and closed"));
            Section("domain-reload-cleanup", DomainReloadCheck);
            Section("scenes", () =>
            {
                GeometrySceneBuilder.CreateAll();
                Report(GeometrySceneBuilder.Names.All(n => File.Exists(GeometrySceneBuilder.ScenePath(n))), "scene-builder",
                       $"{GeometrySceneBuilder.Names.Length} demo scenes written");
            });
            StartPlay();
        }

        static void Single(Action check)
        {
            Begin();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Section(check.Method.Name, check);
            int fails = Summary();
            if (Application.isBatchMode) EditorApplication.Exit(fails == 0 ? 0 : 1);
        }

        public static void RoundTrip() => Single(RoundTripCheck);
        public static void BooleanVolume() => Single(BooleanVolumeCheck);
        public static void SliceCube() => Single(SliceCubeCheck);
        public static void RaycastAgreement() => Single(RaycastAgreementCheck);
        public static void SimplifyTarget() => Single(SimplifyTargetCheck);
        public static void NoGcQueries() => Single(NoGcQueriesCheck);
        public static void ImportRecipe() => Single(ImportRecipeCheck);
        public static void DomainReloadCleanup() => Single(DomainReloadCheck);
        public static void HotSwapPlayground() => Single(HotSwapCheck);

        // ---- bindings, names, kit ---------------------------------------------

        static void Bindings()
        {
            string output = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check", Root, out int code);
            Report(code == 0, "bindings-current", output.Trim().Replace("\n", "; "));
            var r = BindingLayoutCheck.Check();
            Report(r.Problems.Count == 0 && r.Structs > 0, "bindings-layout",
                   $"{r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants match gcc" +
                   (r.Problems.Count == 0 ? "" : ": " + string.Join("; ", r.Problems)));
        }

        static void NamesScan()
        {
            var forbidden = new Regex("FDynamicMesh|UE::|Unreal|Geometry Script|Modeling Mode|Nanite");
            var hits = new List<string>();
            foreach (string folder in new[] { "Packages/" + Package, GeometrySceneBuilder.Folder })
                foreach (string path in Directory.EnumerateFiles(Path.Combine(Root, folder), "*", SearchOption.AllDirectories))
                {
                    if (!path.EndsWith(".cs") && !path.EndsWith(".uss") && !path.EndsWith(".uxml") && !path.EndsWith(".asmdef")) continue;
                    if (path.EndsWith("GeometryValidation.cs")) continue; // holds the pattern
                    if (forbidden.IsMatch(File.ReadAllText(path))) hits.Add(path.Substring(Root.Length + 1));
                }
            Report(hits.Count == 0, "names-in-code-and-ui", hits.Count == 0 ? "no engine names in C# or UI" : string.Join(", ", hits));
        }

        static void Audit()
        {
            var issues = AgesEditorAudit.Run(Package);
            foreach (var issue in issues) Debug.Log($"  {issue.Severity}: {issue.Message}");
            int errors = issues.Count(i => i.Severity == AgesSeverity.Error);
            Report(errors == 0, "editor.audit " + Package, $"{errors} errors, {issues.Count - errors} warnings");
        }

        static void Native()
        {
            NativePluginSettings.Configure();
            var h = GeomSystem.Open();
            Report(h.IsAttached && File.Exists(SystemPaths.Packaged(h)), "library",
                   $"{h.Name} build {h.BuildId} generation {h.Generation}; packaged at {SystemPaths.Packaged(h)}");
        }

        // ---- core behaviour ------------------------------------------------------

        /// <summary>A box with seams, four UV channels, tangents, colours and two submeshes.</summary>
        static Mesh SeamedBox(int cells)
        {
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var tangents = new List<Vector4>();
            var colors = new List<Color>();
            var uvs = new[] { new List<Vector2>(), new List<Vector2>(), new List<Vector2>(), new List<Vector2>() };
            var triangles = new[] { new List<int>(), new List<int>() };
            var faces = new[] { Vector3.right, Vector3.left, Vector3.up, Vector3.down, Vector3.forward, Vector3.back };
            for (int f = 0; f < 6; f++)
            {
                Vector3 n = faces[f];
                Vector3 u = Mathf.Abs(n.y) > 0.5f ? Vector3.right : Vector3.Cross(Vector3.up, n);
                Vector3 v = Vector3.Cross(n, u);
                int first = positions.Count;
                for (int y = 0; y <= cells; y++)
                    for (int x = 0; x <= cells; x++)
                    {
                        float a = x / (float)cells, b = y / (float)cells;
                        positions.Add(n * 0.5f + u * (a - 0.5f) + v * (b - 0.5f));
                        normals.Add(n);
                        tangents.Add(new Vector4(u.x, u.y, u.z, 1));
                        colors.Add(new Color(a, b, f / 6f, 1));
                        for (int c = 0; c < 4; c++) uvs[c].Add(new Vector2(a * (c + 1), b + f + c * 0.25f));
                    }
                for (int y = 0; y < cells; y++)
                    for (int x = 0; x < cells; x++)
                    {
                        int i = first + y * (cells + 1) + x, up = i + cells + 1;
                        var t = triangles[f / 3];
                        // Outward, Unity's way round: cross(b - a, c - a) along the face normal.
                        bool flip = Vector3.Dot(Vector3.Cross(u, v), n) < 0;
                        t.Add(i); t.Add(flip ? up : i + 1); t.Add(flip ? i + 1 : up);
                        t.Add(i + 1); t.Add(flip ? up : up + 1); t.Add(flip ? up + 1 : up);
                    }
            }
            var mesh = new Mesh { name = "Seamed box" };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetTangents(tangents);
            mesh.SetColors(colors);
            for (int c = 0; c < 4; c++) mesh.SetUVs(c, uvs[c]);
            mesh.subMeshCount = 2;
            mesh.SetTriangles(triangles[0], 0);
            mesh.SetTriangles(triangles[1], 1);
            return mesh;
        }

        static List<string> Corners(Mesh mesh)
        {
            var p = mesh.vertices;
            var n = mesh.normals;
            var t = mesh.tangents;
            var c = mesh.colors;
            var uv = Enumerable.Range(0, 4).Select(i =>
            {
                var list = new List<Vector2>();
                mesh.GetUVs(i, list);
                return list;
            }).ToArray();
            var corners = new List<string>();
            var text = new StringBuilder();
            string B(float f) => BitConverter.SingleToInt32Bits(f == 0 ? 0f : f).ToString("x8");
            for (int s = 0; s < mesh.subMeshCount; s++)
                foreach (int i in mesh.GetTriangles(s))
                {
                    text.Clear();
                    text.Append(s).Append('|').Append(B(p[i].x)).Append(B(p[i].y)).Append(B(p[i].z));
                    if (n.Length > i) text.Append('|').Append(B(n[i].x)).Append(B(n[i].y)).Append(B(n[i].z));
                    if (t.Length > i) text.Append('|').Append(B(t[i].x)).Append(B(t[i].y)).Append(B(t[i].z)).Append(B(t[i].w));
                    if (c.Length > i) text.Append('|').Append(B(c[i].r)).Append(B(c[i].g)).Append(B(c[i].b)).Append(B(c[i].a));
                    foreach (var list in uv)
                        if (list.Count > i) text.Append('|').Append(B(list[i].x)).Append(B(list[i].y));
                    corners.Add(text.ToString());
                }
            return corners;
        }

        static void RoundTripCheck()
        {
            var source = SeamedBox(4);
            using (var mesh = AgesMesh.FromMesh(source))
            {
                var info = mesh.Info;
                var back = mesh.ToMesh();
                var a = Corners(source);
                var b = Corners(back);
                int differing = a.Count == b.Count ? a.Where((corner, i) => corner != b[i]).Count() : -1;
                string first = differing > 0 ? $"; first: {a.Where((corner, i) => corner != b[i]).First()} became {b.Where((corner, i) => corner != a[i]).First()}" : "";
                Report(differing == 0 && info.boundary_edge_count == 0 && back.vertexCount == source.vertexCount && back.subMeshCount == 2,
                       "round-trip",
                       $"{a.Count} corners, {differing} differ; {source.vertexCount} -> {info.vertex_count} welded -> {back.vertexCount} vertices, " +
                       $"{info.boundary_edge_count} open edges{first}");
                Object.DestroyImmediate(back);
            }
            Object.DestroyImmediate(source);
        }

        static void BooleanVolumeCheck()
        {
            using (var box = AgesMesh.Primitive(PrimitiveKind.Box, new Vector3(2, 2, 2), new Vector3Int(4, 4, 4)))
            using (var sphere = AgesMesh.Primitive(PrimitiveKind.BoxSphere, new Vector3(0.7f, 0, 0), new Vector3Int(32, 32, 32)))
            using (var request = AgesGeometry.Boolean(box, sphere, box, GeometryDefaults.Boolean(BooleanKind.Difference), null,
                                                     Matrix4x4.Translate(new Vector3(1, 0.1f, -0.15f))))
            {
                var report = request.Execute();
                var check = box.CheckMesh();
                double removed = 8 - check.volume, expected = 2.0 / 3.0 * Math.PI * 0.7 * 0.7 * 0.7;
                double error = Math.Abs(removed - expected) / expected;
                Report(report.Succeeded && error < 0.01 && box.Info.boundary_edge_count == 0, "boolean-volume",
                       $"cube minus half a sphere removed {removed:0.00000} m³, analytic {expected:0.00000} ({error * 100:0.000}%), " +
                       $"{box.TriangleCount} triangles, {box.Info.boundary_edge_count} open edges");
            }
        }

        static void SliceCubeCheck()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var body = cube.AddComponent<Rigidbody>();
            body.mass = 10;
            var source = cube.AddComponent<AgesMeshSource>();
            var slicer = cube.AddComponent<AgesSlicer>();
            var other = slicer.Slice(new Plane(new Vector3(1, 2, 0.5f).normalized, new Vector3(0.05f, 0.1f, 0)));
            if (other == null)
            {
                Report(false, "slice-cube", "the plane missed");
                Object.DestroyImmediate(cube);
                return;
            }
            var otherSource = other.GetComponent<AgesMeshSource>();
            double a = source.Mesh.Volume, b = otherSource.Mesh.Volume;
            bool Hull(GameObject go) => go.TryGetComponent<MeshCollider>(out var c) && c.convex && c.sharedMesh != null && c.sharedMesh.vertexCount >= 4;
            float mass = body.mass + other.GetComponent<Rigidbody>().mass;
            Report(Math.Abs(a + b - 1) < 1e-4 && Hull(cube) && Hull(other) && Mathf.Abs(mass - 10) < 1e-3f, "slice-cube",
                   $"volumes {a:0.000000} + {b:0.000000} = {a + b:0.000000}; convex colliders {Hull(cube)} and {Hull(other)}; mass {mass:0.000}");
            source.Mesh.Dispose();
            otherSource.Mesh.Dispose();
            Object.DestroyImmediate(other);
            Object.DestroyImmediate(cube);
        }

        static void RaycastAgreementCheck()
        {
            var rock = GeometryDemo.Rock(24, 1, 5);
            var go = new GameObject("Rock", typeof(MeshCollider));
            go.GetComponent<MeshCollider>().sharedMesh = rock;
            Physics.SyncTransforms();
            const int count = 1000;
            var random = new System.Random(11);
            float R() => (float)random.NextDouble() * 2 - 1;
            using (var mesh = AgesMesh.FromMesh(rock))
            using (var spatial = new AgesSpatial(mesh))
            using (var rays = new NativeArray<AgesGeomRay>(count, Allocator.TempJob))
            using (var hits = new NativeArray<AgesGeomRayHit>(count, Allocator.TempJob))
            {
                var writable = rays;
                for (int i = 0; i < count; i++)
                {
                    var origin = new Vector3(R(), R(), R()).normalized * 3;
                    var through = new Vector3(R(), R(), R()) * 1.1f;
                    writable[i] = new AgesGeomRay
                    {
                        origin = GeomMath.Vec(origin), direction = GeomMath.Vec((through - origin).normalized), max_distance = 10,
                    };
                }
                spatial.Build();
                spatial.ScheduleRaycasts(rays, hits).Complete();
                int agree = 0, hit = 0;
                double worst = 0;
                for (int i = 0; i < count; i++)
                {
                    bool unity = Physics.Raycast(GeomMath.Vector(rays[i].origin), GeomMath.Vector(rays[i].direction), out var info, 10);
                    bool ours = hits[i].triangle >= 0;
                    if (unity != ours) continue;
                    if (ours)
                    {
                        double d = Math.Abs(info.distance - hits[i].distance);
                        if (d > 1e-4) continue;
                        worst = Math.Max(worst, d);
                        hit++;
                    }
                    agree++;
                }
                Report(agree >= count - 2 && hit > count / 4, "raycast-agreement",
                       $"{agree}/{count} rays agree with PhysX ({hit} hits, largest distance difference {worst:0.0e0} m)");
            }
            Object.DestroyImmediate(go);
            Object.DestroyImmediate(rock);
        }

        static void SimplifyTargetCheck()
        {
            using (var sphere = AgesMesh.Primitive(PrimitiveKind.BoxSphere, new Vector3(1, 0, 0), new Vector3Int(130, 130, 130)))
            {
                int before = sphere.TriangleCount, target = before / 10;
                var watch = System.Diagnostics.Stopwatch.StartNew();
                GeometryReport report;
                using (var request = AgesGeometry.Simplify(sphere, GeometryDefaults.Simplify(target)))
                    report = request.Execute();
                watch.Stop();
                int after = sphere.TriangleCount;
                Report(report.Succeeded && before >= 200000 && Math.Abs(after - target) <= target / 100, "simplify-target",
                       $"{before:N0} -> {after:N0} triangles (asked {target:N0}) in {watch.Elapsed.TotalMilliseconds:0} ms");
            }
        }

        static void NoGcQueriesCheck()
        {
            const int count = 256;
            using (var mesh = AgesMesh.Primitive(PrimitiveKind.BoxSphere, new Vector3(1, 0, 0), new Vector3Int(32, 32, 32)))
            using (var spatial = new AgesSpatial(mesh, winding: true))
            using (var rays = new NativeArray<AgesGeomRay>(count, Allocator.Persistent))
            using (var hits = new NativeArray<AgesGeomRayHit>(count, Allocator.Persistent))
            using (var points = new NativeArray<AgesGeomPointQuery>(count, Allocator.Persistent))
            using (var closest = new NativeArray<AgesGeomClosest>(count, Allocator.Persistent))
            using (var positions = new NativeArray<Vector3>(count, Allocator.Persistent))
            using (var winding = new NativeArray<float>(count, Allocator.Persistent))
            {
                var r = rays;
                var p = points;
                var q = positions;
                for (int i = 0; i < count; i++)
                {
                    var at = new Vector3(Mathf.Sin(i), Mathf.Cos(i * 1.3f), Mathf.Sin(i * 0.7f)) * 2;
                    r[i] = new AgesGeomRay { origin = GeomMath.Vec(at), direction = GeomMath.Vec(-at.normalized), max_distance = 10 };
                    p[i] = new AgesGeomPointQuery { point = GeomMath.Vec(at), max_distance = 10 };
                    q[i] = at * 0.5f;
                }
                spatial.Build();
                void Batch()
                {
                    spatial.Raycast(r, hits);
                    spatial.ClosestPoints(p, closest);
                    spatial.Winding(q, winding);
                }
                Batch();
                var recorder = Recorder.Get("GC.Alloc");
                recorder.FilterToCurrentThread();
                int Count(Action body)
                {
                    recorder.enabled = false;
                    recorder.enabled = true;
                    body();
                    recorder.enabled = false;
                    return recorder.sampleBlockCount;
                }
                // The counter has to see an allocation, or a zero below means nothing.
                object keep = null;
                int sanity = Count(() => keep = new byte[1024]);
                Action hundred = () =>
                {
                    for (int i = 0; i < 100; i++) Batch();
                };
                int allocations = Count(hundred);
                GC.KeepAlive(keep);
                Report(sanity > 0 && allocations == 0 && hits.Count(h => h.triangle >= 0) > 0, "no-gc-queries",
                       $"{allocations} managed allocations over 100 batches of {count} ray, closest and winding queries " +
                       $"(counter sees a test allocation: {sanity > 0})");
            }
        }

        static void ImportRecipeCheck()
        {
            const string folder = "Assets/AgesGeometryImportTest";
            const string rulesPath = GeometryPostprocessor.DefaultRulesPath;
            if (File.Exists(rulesPath))
            {
                Report(false, "import-recipe", rulesPath + " already exists; the test would overwrite it");
                return;
            }
            MeshTarget.CreateFolders(folder);
            MeshTarget.CreateFolders(Path.GetDirectoryName(rulesPath).Replace('\\', '/'));
            try
            {
                var recipe = ScriptableObject.CreateInstance<GeometryRecipe>();
                recipe.steps.Add(new SimplifyStep { percent = 80 });
                recipe.steps.Add(new NormalsStep());
                recipe.steps.Add(new TangentsStep());
                AssetDatabase.CreateAsset(recipe, folder + "/Recipe.asset");
                var rules = ScriptableObject.CreateInstance<GeometryImportRules>();
                rules.rules.Add(new GeometryImportRules.Rule
                {
                    name = "Test", folder = folder, recipe = recipe,
                    lods = new List<LodLevel> { new LodLevel(50, 0.3f), new LodLevel(10, 0.05f) },
                });
                AssetDatabase.CreateAsset(rules, rulesPath);
                AssetDatabase.SaveAssets();

                // A latitude-longitude sphere as OBJ, with UVs.
                const int lat = 40, lon = 60;
                var obj = new StringBuilder("o Ball\n");
                for (int y = 0; y <= lat; y++)
                    for (int x = 0; x <= lon; x++)
                    {
                        float a = Mathf.PI * y / lat, b = 2 * Mathf.PI * x / lon;
                        float s = y == 0 || y == lat ? 0 : Mathf.Sin(a);
                        float bx = x == lon ? 0 : b;
                        obj.Append(FormattableString.Invariant($"v {s * Mathf.Cos(bx):R} {Mathf.Cos(a):R} {s * Mathf.Sin(bx):R}\n"));
                        obj.Append(FormattableString.Invariant($"vt {x / (float)lon:R} {1 - y / (float)lat:R}\n"));
                    }
                int At(int y, int x) => y * (lon + 1) + x + 1;
                for (int y = 0; y < lat; y++)
                    for (int x = 0; x < lon; x++)
                    {
                        if (y > 0) obj.Append($"f {At(y, x)}/{At(y, x)} {At(y, x + 1)}/{At(y, x + 1)} {At(y + 1, x)}/{At(y + 1, x)}\n");
                        if (y < lat - 1) obj.Append($"f {At(y, x + 1)}/{At(y, x + 1)} {At(y + 1, x + 1)}/{At(y + 1, x + 1)} {At(y + 1, x)}/{At(y + 1, x)}\n");
                    }
                string path = folder + "/Ball.obj";
                File.WriteAllText(path, obj.ToString());
                int errors = 0;
                void Count(string message, string stack, LogType type)
                {
                    if (type != LogType.Log && type != LogType.Warning) errors++;
                }
                Application.logMessageReceived += Count;
                try { AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport); }
                finally { Application.logMessageReceived -= Count; }

                var model = AssetDatabase.LoadAssetAtPath<GameObject>(path);
                var group = model.GetComponentInChildren<LODGroup>(true);
                var counts = group == null ? new int[0] : group.GetLODs()
                    .Select(l => (int)l.renderers[0].GetComponent<MeshFilter>().sharedMesh.GetIndexCount(0) / 3).ToArray();
                var main = group != null ? group.GetLODs()[0].renderers[0].GetComponent<MeshFilter>().sharedMesh : null;
                int full = (lat - 1) * lon * 2;
                bool ok = counts.Length == 3 && counts[0] < full * 0.9f && counts[1] < counts[0] && counts[2] < counts[1] &&
                          main.HasVertexAttribute(VertexAttribute.Tangent) && errors == 0;
                Report(ok, "import-recipe",
                       $"OBJ of {full:N0} triangles imported with LODs of {string.Join(" / ", counts)} triangles, " +
                       $"tangents {main != null && main.HasVertexAttribute(VertexAttribute.Tangent)}, " +
                       $"Read/Write {main != null && main.isReadable}, {errors} errors");
            }
            finally
            {
                AssetDatabase.DeleteAsset(rulesPath);
                AssetDatabase.DeleteAsset(folder);
            }
        }

        // ---- editor ------------------------------------------------------------

        static void Inspectors()
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var objects = new Object[]
            {
                go.AddComponent<AgesMeshSource>(), go.AddComponent<AgesSlicer>(), go.AddComponent<AgesBooleanBrush>(),
                ScriptableObject.CreateInstance<GeometryRecipe>(), ScriptableObject.CreateInstance<GeometryImportRules>(),
            };
            ((GeometryRecipe)objects[3]).steps.Add(new SimplifyStep());
            var built = new List<string>();
            foreach (var o in objects)
            {
                var editor = UnityEditor.Editor.CreateEditor(o);
                var ui = editor.CreateInspectorGUI();
                if (editor is AgesInspector && ui != null) built.Add(o.GetType().Name);
                Object.DestroyImmediate(editor);
            }
            Report(built.Count == objects.Length, "editor.inspectors", "built: " + string.Join(", ", built));
            Object.DestroyImmediate(objects[3]);
            Object.DestroyImmediate(objects[4]);
            Object.DestroyImmediate(go);
        }

        static void UndoCheck()
        {
            // A menu command on the selection, undone.
            var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            var filter = ball.GetComponent<MeshFilter>();
            var original = filter.sharedMesh;
            Selection.activeGameObject = ball;
            Undo.IncrementCurrentGroup();
            int changed = GeometryMenus.ApplyToSelection(new SimplifyStep { percent = 25 }, "Simplify");
            bool replaced = filter.sharedMesh != original;
            Undo.PerformUndo();
            Report(changed == 1 && replaced && filter.sharedMesh == original, "editor.undo command",
                   $"changed {changed}, replaced {replaced}, restored {filter.sharedMesh == original}");

            // The tools window: run, apply, undo.
            var tools = GeometryToolsWindow.Open();
            tools.BuildInto(tools.rootVisualElement);
            tools.SetTarget(ball);
            tools.Select(GeometryToolsWindow.Op.Remesh);
            Undo.IncrementCurrentGroup();
            bool ran = tools.Run(wait: true);
            bool applied = tools.Apply();
            var after = filter.sharedMesh;
            Undo.PerformUndo();
            Report(ran && applied && after != original && filter.sharedMesh == original, "editor.undo tools-window",
                   $"ran {ran}, applied {applied}, restored {filter.sharedMesh == original}");
            tools.Close();

            // LOD generator: assets and an LODGroup, undone.
            Selection.activeGameObject = ball;
            var lods = LodGeneratorWindow.Open();
            Undo.IncrementCurrentGroup();
            bool existed = AssetDatabase.IsValidFolder("Assets/AgesGeometry");
            lods.GenerateNow();
            var group = ball.GetComponent<LODGroup>();
            int levels = group != null ? group.lodCount : 0, children = ball.transform.childCount;
            Undo.PerformUndo();
            Report(levels == 5 && children == 4 && ball.GetComponent<LODGroup>() == null && ball.transform.childCount == 0,
                   "editor.undo lod-generator",
                   $"{levels} levels, {children} children; after undo LODGroup {ball.GetComponent<LODGroup>() != null}, {ball.transform.childCount} children");
            lods.Close();
            if (!existed) AssetDatabase.DeleteAsset("Assets/AgesGeometry");

            // Boolean brush baked into a mesh source.
            var block = GameObject.CreatePrimitive(PrimitiveType.Cube);
            block.transform.position = new Vector3(5, 0, 0);
            var source = block.AddComponent<AgesMeshSource>();
            var brushObject = new GameObject("Brush");
            brushObject.transform.position = new Vector3(5.5f, 0.5f, -0.5f);
            var brush = brushObject.AddComponent<AgesBooleanBrush>();
            brush.target = source;
            brush.size = Vector3.one * 0.8f;
            var cube = block.GetComponent<MeshFilter>().sharedMesh;
            Undo.IncrementCurrentGroup();
            var report = AgesBooleanBrushInspector.Bake(brush);
            double volume;
            using (var baked = AgesMesh.FromMesh(block.GetComponent<MeshFilter>().sharedMesh)) volume = baked.Volume;
            Undo.PerformUndo();
            Report(report.Succeeded && volume < 0.999 && volume > 0.8 && block.GetComponent<MeshFilter>().sharedMesh == cube,
                   "editor.undo brush-bake", $"volume {volume:0.0000} after baking; restored {block.GetComponent<MeshFilter>().sharedMesh == cube}");

            Selection.activeObject = null;
            Object.DestroyImmediate(brushObject);
            Object.DestroyImmediate(block);
            Object.DestroyImmediate(ball);
        }

        static void MeshReportCheck()
        {
            // A cube with one face missing has one hole of four edges.
            var box = SeamedBox(1);
            var triangles = box.GetTriangles(1);
            box.SetTriangles(triangles.Take(triangles.Length - 6).ToArray(), 1);
            var go = new GameObject("Open box", typeof(MeshFilter), typeof(MeshRenderer));
            go.GetComponent<MeshFilter>().sharedMesh = box;
            var window = MeshReportWindow.Open();
            window.BuildInto(window.rootVisualElement);
            window.SetTarget(go);
            var check = window.Analyse(true);
            Report(check.boundary_loops == 1 && check.degenerate_triangles == 0, "mesh-report",
                   $"{check.boundary_loops} hole, {check.degenerate_triangles} degenerate triangles, {check.components} part(s)");
            window.Close();

            using (var mesh = AgesMesh.FromMesh(box))
            using (var fill = AgesGeometry.FillHoles(mesh, GeometryDefaults.FillHoles(FillMethod.Smooth)))
            {
                var report = fill.Execute();
                Report(report.Succeeded && mesh.Info.boundary_edge_count == 0, "fill-holes smooth",
                       $"{report}; {mesh.Info.boundary_edge_count} open edges after");
            }
            Object.DestroyImmediate(go);
            Object.DestroyImmediate(box);
        }

        static void DomainReloadCheck()
        {
            GeomSystem.Open();
            // Meshes nobody disposes, as scripts reloaded under them would leave behind.
            var lost = AgesMesh.Primitive(PrimitiveKind.Box, Vector3.one);
            var other = AgesMesh.Primitive(PrimitiveKind.Box, Vector3.one);
            var spatial = new AgesSpatial(lost);
            spatial.Build();
            var kept = AgesMesh.Primitive(PrimitiveKind.Box, Vector3.one, owner: MeshOwner.Editor);
            ulong keptId = kept.Id;
            int before = GeomSystem.ListMeshes().Count;
            int destroyed = GeomSystem.SimulateDomainReload();
            var meshes = GeomSystem.ListMeshes();
            int transient = meshes.Count(m => ((m.user >> 40) & 0xFF) == (ulong)MeshOwner.Transient);
            Report(destroyed >= 2 && transient == 0 && meshes.Any(m => m.id == keptId), "domain-reload-cleanup",
                   $"{before} meshes, {destroyed} orphans destroyed, {transient} transient left, editor mesh kept {meshes.Any(m => m.id == keptId)}");
            kept.Dispose();
            GC.KeepAlive(other);
        }

        // ---- play mode ----------------------------------------------------------

        sealed class Recording
        {
            public string Scene, Video;
            public float Seconds, ShotAt;
        }

        static readonly Recording[] Recordings =
        {
            new Recording { Scene = "Slice", Video = "slicer-cutting-physics-pile", Seconds = 15, ShotAt = 5.4f },
            new Recording { Scene = "Boolean", Video = "live-boolean-union-difference-intersection", Seconds = 14, ShotAt = 3.2f },
            new Recording { Scene = "Lod", Video = "lod-levels-with-wireframe", Seconds = 10, ShotAt = 1f },
            new Recording { Scene = "Voxel", Video = "voxel-wrap-grow-shrink", Seconds = 14, ShotAt = 1.8f },
            new Recording { Scene = "Uv", Video = null, Seconds = 0, ShotAt = 1.5f },
        };

        static Recording[] s_Run = Recordings;
        static bool s_Partial, s_Video = true;
        static int s_Scene, s_Step, s_Frame, s_Errors, s_StartFrame;
        static double s_Since;
        static string s_FirstError;
        static RenderTexture s_Large, s_Small;
        static Texture2D s_Image;

        /// <summary>The import rule check and the slicer recording only (after a change to either).</summary>
        public static void ImportAndSlice()
        {
            Begin();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Section("import-recipe", ImportRecipeCheck);
            s_Run = Recordings.Where(r => r.Scene == "Slice").ToArray();
            s_Partial = true;
            StartPlay();
        }

        static void StartPlay()
        {
            s_Scene = 0;
            s_Step = -1;
            s_Since = EditorApplication.timeSinceStartup;
            EditorApplication.update += PlayStep;
            EditorApplication.EnterPlaymode();
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (type != LogType.Exception && type != LogType.Error && type != LogType.Assert) return;
            s_Errors++;
            s_FirstError ??= message;
        }

        static void Next(int step)
        {
            s_Step = step;
            s_Since = EditorApplication.timeSinceStartup;
        }

        static void Load(string name) =>
            EditorSceneManager.LoadSceneInPlayMode(GeometrySceneBuilder.ScenePath(name), new LoadSceneParameters(LoadSceneMode.Single));

        static GeometryDemo Demo() =>
            SceneManager.GetActiveScene().name.EndsWith("Demo") ? Object.FindAnyObjectByType<GeometryDemo>() : null;

        static void PlayStep()
        {
            if (!EditorApplication.isPlaying)
            {
                if (EditorApplication.timeSinceStartup - s_Since > 180) FinishPlay("play mode did not start");
                return;
            }
            EditorApplication.QueuePlayerLoopUpdate();
            try
            {
                if (EditorApplication.timeSinceStartup - s_Since > 900) throw new TimeoutException($"scene {s_Scene}, step {s_Step}");
                var recording = s_Run[s_Scene];
                var demo = Demo();
                switch (s_Step)
                {
                    case -1:
                        Application.logMessageReceived += OnLog;
                        Load(recording.Scene);
                        Next(0);
                        break;
                    case 0: // smoke: the scene runs by itself for 120 frames
                        if (demo == null || demo.gameObject.scene.name != recording.Scene + "Demo") return;
                        s_StartFrame = Time.frameCount;
                        s_Errors = 0;
                        s_FirstError = null;
                        Next(1);
                        break;
                    case 1:
                        int frames = Time.frameCount - s_StartFrame;
                        if (frames < 120 && EditorApplication.timeSinceStartup - s_Since < 60) return;
                        Report(frames >= 120 && s_Errors == 0 && demo.Elapsed > 0, $"smoke {recording.Scene}",
                               $"{frames} frames, {demo.Elapsed:0.00} s, {s_Errors} errors{(s_FirstError == null ? "" : ": " + s_FirstError)}");
                        GeometryDemo.StartManual = true;
                        Load(recording.Scene); // again, fresh, driven in fixed steps
                        Next(3);
                        break;
                    case 3:
                        // The old scene's demo stays until the new one is in.
                        if (demo == null || !demo.manualStep) return;
                        demo.EnsureBuilt();
                        s_Frame = 0;
                        s_Errors = 0;
                        s_FirstError = null;
                        Warm();
                        Next(4);
                        break;
                    case 4:
                        if (!RecordSome(recording, demo)) return;
                        Check(recording, demo);
                        GeometryDemo.StartManual = false;
                        s_Scene++;
                        if (s_Scene < s_Run.Length)
                        {
                            Load(s_Run[s_Scene].Scene);
                            Next(0);
                        }
                        else
                        {
                            s_Scene--;
                            if (!s_Partial) HotSwapCheck();
                            FinishPlay(null);
                        }
                        break;
                }
            }
            catch (Exception e)
            {
                FinishPlay("exception: " + e);
            }
        }

        static void Check(Recording recording, GeometryDemo demo)
        {
            bool ok = s_Errors == 0;
            string detail = $"{s_Errors} errors{(s_FirstError == null ? "" : ": " + s_FirstError)}";
            switch (demo)
            {
                case SliceDemo slice:
                    ok &= slice.Cuts >= 8;
                    detail += $", {slice.Cuts} cuts into {slice.Pieces} pieces, last blade {slice.LastCutMilliseconds:0.0} ms";
                    break;
                case BooleanDemo boolean:
                    ok &= boolean.Failures == 0 && boolean.Evaluations >= 3 * recording.Seconds * Fps;
                    detail += $", {boolean.Evaluations} booleans, {boolean.Failures} failed";
                    break;
                case LodDemo lod:
                    ok &= lod.Triangles.Length == 5 && lod.Triangles.Zip(lod.Triangles.Skip(1), (a, b) => b < a).All(x => x);
                    detail += $", {string.Join(" / ", lod.Triangles)} triangles, levels in {lod.GenerateMilliseconds:0} ms";
                    break;
                case VoxelDemo voxel:
                    ok &= voxel.Failures == 0;
                    detail += $", {voxel.Failures} failed offsets";
                    break;
                case UvDemo uv:
                    ok &= uv.Unwrapped == 3;
                    detail += $", {uv.Unwrapped} of 3 unwraps";
                    break;
            }
            Report(ok, $"demo {recording.Scene}", detail);
        }

        /// <summary>The first renders of a batch session can come out with lit meshes black.</summary>
        static void Warm()
        {
            for (int i = 0; i < 3; i++) Render();
        }

        static Texture2D Render()
        {
            if (s_Large == null)
            {
                s_Large = new RenderTexture(3840, 2160, 24) { filterMode = FilterMode.Bilinear };
                s_Small = new RenderTexture(1920, 1080, 0);
                s_Image = new Texture2D(1920, 1080, TextureFormat.RGB24, false);
            }
            var request = new RenderPipeline.StandardRequest { destination = s_Large };
            RenderPipeline.SubmitRenderRequest(Camera.main, request);
            Graphics.Blit(s_Large, s_Small); // twice the size and halved: smooth edges
            RenderTexture.active = s_Small;
            s_Image.ReadPixels(new Rect(0, 0, 1920, 1080), 0, 0);
            s_Image.Apply();
            RenderTexture.active = null;
            return s_Image;
        }

        /// <summary>A few frames per editor update. True when the recording is done.</summary>
        static bool RecordSome(Recording recording, GeometryDemo demo)
        {
            int shot = Mathf.RoundToInt(recording.ShotAt * Fps);
            int frames = Mathf.Max(shot + 1, Mathf.RoundToInt(recording.Seconds * Fps));
            string video = recording.Video == null || !s_Video ? null : Path.Combine(Root, "Logs/ages_video", recording.Video);
            if (video != null && s_Frame == 0)
            {
                if (Directory.Exists(video)) Directory.Delete(video, true);
                Directory.CreateDirectory(video);
            }
            for (int i = 0; i < 8 && s_Frame < frames; i++, s_Frame++)
            {
                demo.Step(1f / Fps);
                bool still = s_Frame == shot;
                if (video == null && !still) continue;
                var png = Render().EncodeToPNG();
                if (video != null) File.WriteAllBytes(Path.Combine(video, $"frame_{s_Frame:00000}.png"), png);
                if (!still) continue;
                Directory.CreateDirectory(Path.Combine(Root, "Logs/geom_shots"));
                File.WriteAllBytes(Path.Combine(Root, "Logs/geom_shots", recording.Scene + ".png"), png);
            }
            return s_Frame >= frames;
        }

        /// <summary>The same boolean frames with and without a library swap in the middle give the same bytes.</summary>
        static void HotSwapCheck()
        {
            Section("hot-swap", () =>
            {
                string packaged = SystemPaths.Resolve(GeomSystem.Open());
                string copy = Path.Combine(Root, "Logs/geom_swap", Path.GetFileName(packaged));
                Directory.CreateDirectory(Path.GetDirectoryName(copy));
                File.Copy(packaged, copy, true);
                uint generation = 0;
                bool swapped = false;
                string Run(bool swap)
                {
                    var go = new GameObject("Hot swap playground");
                    var demo = go.AddComponent<BooleanDemo>();
                    demo.manualStep = true;
                    var shader = Shader.Find("Universal Render Pipeline/Lit");
                    var material = new Material(shader);
                    demo.materials = new[] { material };
                    demo.capMaterial = demo.wireMaterial = material;
                    for (int frame = 0; frame < 40; frame++)
                    {
                        if (swap && frame == 20)
                        {
                            generation = (uint)GeomSystem.Handle.Generation;
                            swapped = HotSwap.Swap("geom", copy).Succeeded;
                        }
                        demo.Step(1f / Fps);
                    }
                    var bytes = new List<byte>();
                    foreach (var filter in go.GetComponentsInChildren<MeshFilter>())
                    {
                        if (filter.name == "Wire") continue;
                        foreach (var v in filter.sharedMesh.vertices)
                        {
                            bytes.AddRange(BitConverter.GetBytes(v.x));
                            bytes.AddRange(BitConverter.GetBytes(v.y));
                            bytes.AddRange(BitConverter.GetBytes(v.z));
                        }
                        foreach (int i in filter.sharedMesh.triangles) bytes.AddRange(BitConverter.GetBytes(i));
                    }
                    var failures = demo.Failures;
                    Object.DestroyImmediate(go);
                    Object.DestroyImmediate(material);
                    using (var sha = System.Security.Cryptography.SHA256.Create())
                        return $"{BitConverter.ToString(sha.ComputeHash(bytes.ToArray())).Replace("-", "").Substring(0, 16)} " +
                               $"({bytes.Count} bytes, {failures} failures)";
                }
                string plain = Run(false), mixed = Run(true);
                Report(swapped && plain == mixed && GeomSystem.Handle.Generation > generation, "hot-swap",
                       $"without swap {plain}, swapped at frame 20 {mixed}; swap {swapped}, generation {generation} -> {GeomSystem.Handle.Generation}");
            });
        }

        static void FinishPlay(string problem)
        {
            EditorApplication.update -= PlayStep;
            Application.logMessageReceived -= OnLog;
            GeometryDemo.StartManual = false;
            if (problem != null) Report(false, "play-mode", problem);
            if (EditorApplication.isPlaying)
            {
                EditorApplication.ExitPlaymode();
                EditorApplication.update += AfterPlay;
            }
            else
            {
                AfterPlay();
            }
        }

        /// <summary>Back in edit mode: the summary, then the window screenshots, which exit the editor.</summary>
        static void AfterPlay()
        {
            if (EditorApplication.isPlaying) return;
            EditorApplication.update -= AfterPlay;
            if (s_Partial)
            {
                int fails = Summary();
                if (Application.isBatchMode) EditorApplication.Exit(fails == 0 ? 0 : 1);
                return;
            }
            Section("screenshots-selection", () =>
            {
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var rock = new GameObject("Rock", typeof(MeshFilter), typeof(MeshRenderer));
                var mesh = GeometryDemo.Rock(24, 1, 3);
                // A patch missing, so the report has something to show.
                var triangles = mesh.triangles;
                mesh.triangles = triangles.Skip(360).ToArray();
                rock.GetComponent<MeshFilter>().sharedMesh = mesh;
                Selection.activeGameObject = rock;
            });
            Summary();
            AgesWindowCapture.CaptureDocs();
        }
    }
}
