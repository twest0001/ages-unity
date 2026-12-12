// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Batch-mode screenshots of AGES windows (docs/EDITOR-UX.md section 13). Batch mode
    /// does not draw editor windows, so each [AgesCapture] window is built into a runtime
    /// UI Toolkit panel that renders to a texture, styled with the editor's own common
    /// stylesheet plus the AGES sheets, in Play mode; one PNG per skin goes to
    /// docs/editor-shots/. It also opens each window for real and logs AGES-PASS/FAIL.
    ///   Unity -batchmode -force-vulkan -projectPath . -executeMethod Ages.EditorKit.AgesWindowCapture.CaptureDocs
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // runs across the Play mode transition
    public static class AgesWindowCapture
    {
        const string PendingKey = "Ages.Capture.Pending";
        const string FailedKey = "Ages.Capture.Failed";
        const string TssPath = "Packages/" + AgesStyles.PackageName + "/Editor/Capture/AgesCapture.tss";

        struct Job
        {
            public Type Type;
            public AgesCaptureAttribute Attr;
            public bool Dark;
            /// <summary>For an inspector shot: the inspected type; Type is then the AgesInspector class.</summary>
            public Type Inspected;
            /// <summary>A before/after inspector shot: the [AgesFixShot] method that builds the broken state.</summary>
            public MethodInfo Shot;
            /// <summary>For a free-form shot: builds the content into the host; Label is the file name stem.</summary>
            public Action<VisualElement, bool> Build;
            public string Label;
            public int W, H;
        }

        static AgesFixShot s_ShotData;
        static int s_ShotStage;

        const string ModeKey = "Ages.Capture.Mode";
        const string InspectorWidthKey = "Ages.Capture.InspectorWidth";
        static VisualElement s_Content;
        static UnityEngine.Object s_Target;
        static UnityEditor.Editor s_Editor;
        static int s_CropHeight;

        static List<Job> s_Jobs;
        static int s_Index, s_Frame;
        static GameObject s_Go;
        static RenderTexture s_Rt;
        static PanelSettings s_Panel;

        /// <summary>docs/editor-shots, or the folder given with -agesShotDir &lt;path&gt;.</summary>
        public static string OutputFolder
        {
            get
            {
                var args = Environment.GetCommandLineArgs();
                int i = Array.IndexOf(args, "-agesShotDir");
                return i >= 0 && i + 1 < args.Length ? args[i + 1] : Path.Combine(Ages.SystemPaths.ProjectRoot, "docs", "editor-shots");
            }
        }

        /// <summary>
        /// Batch entry point for inspector and window screenshots, dark skin only, no audit:
        /// every AgesInspector whose inspected type lives in one of the packages named after
        /// -agesShotPackages (comma separated, e.g. com.twest.ages.camera,com.twest.ages.wind), plus the
        /// [AgesCapture] windows named after -agesShotWindows. Output goes to -agesShotDir.
        /// </summary>
        public static void CaptureFixes()
        {
            SessionState.SetString(ModeKey, "fixes");
            SessionState.SetBool(FailedKey, false);
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        /// <summary>
        /// Batch entry point for the Hub's "Available systems" shots (dark skin): the real state of this project,
        /// then (-agesShotMock 1) a running install, a git-missing error and an "also remove" prompt.
        /// Options: -agesShotDir, -agesShotPrefix (file name start), -agesShotCategory, -agesShotRemove &lt;package&gt;.
        /// </summary>
        public static void CaptureHubInstall() => CaptureHubInstall(false);

        /// <summary>As above; <paramref name="alreadyFailed"/> carries an earlier check's failure into the exit code.</summary>
        public static void CaptureHubInstall(bool alreadyFailed)
        {
            SessionState.SetString(ModeKey, "hubinstall");
            SessionState.SetBool(FailedKey, alreadyFailed);
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        /// <summary>
        /// Batch entry point for before/after shots of inspectors with fix buttons: every static method marked
        /// [AgesFixShot] builds an object with problems and names the fixes to press. Dark skin; one PNG before and
        /// one after, written to -agesShotDir as &lt;name&gt;-before-dark.png and &lt;name&gt;-after-dark.png.
        /// </summary>
        public static void CaptureFixShots()
        {
            SessionState.SetString(ModeKey, "fixshots");
            SessionState.SetBool(FailedKey, false);
            SessionState.SetBool(PendingKey, true);
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        static IEnumerable<Job> HubInstallJobs()
        {
            string prefix = Arg("-agesShotPrefix");
            string category = Arg("-agesShotCategory");
            string remove = Arg("-agesShotRemove");
            bool mock = Arg("-agesShotMock") == "1";
            string stem = string.IsNullOrEmpty(prefix) ? "hub-systems" : "hub-systems-" + prefix;
            AgesSystemsView View(VisualElement host, bool dark, Func<InstallPlan, InstallJob> run = null)
            {
                AgesStyles.Apply(host, dark);
                var title = new Label("Available systems");
                title.style.unityFontStyleAndWeight = FontStyle.Bold;
                title.style.fontSize = 13;
                title.style.marginLeft = title.style.marginTop = title.style.marginBottom = 6;
                host.Add(title);
                var v = new AgesSystemsView(AgesCatalog.LoadShipped(), AgesInstaller.ReadInstalled, AgesPackageSource.Detect(),
                    Path.GetFullPath(Path.Combine(Application.dataPath, "..", "Packages")), run ?? (p => null));
                v.style.marginLeft = v.style.marginRight = 6;
                if (!string.IsNullOrEmpty(category)) v.SetFilter("", category);
                host.Add(v);
                return v;
            }
            // The whole Hub window: licence, hot-swap, installed systems with each library on disk or loaded, available systems.
            yield return new Job
            {
                Dark = true, Label = stem.Replace("systems", "window"), W = 980, H = 2100, Build = (host, dark) =>
                {
                    var window = (AgesWindow)ScriptableObject.CreateInstance<AgesHubWindow>();
                    window.BuildInto(host);
                    if (!string.IsNullOrEmpty(category)) host.Query<AgesSystemsView>().First()?.SetFilter("", category);
                }
            };
            yield return new Job { Dark = true, Label = stem, Build = (host, dark) => View(host, dark) };
            if (!string.IsNullOrEmpty(remove))
                yield return new Job { Dark = true, Label = stem + "-confirm-remove", Build = (host, dark) => View(host, dark).ShowRemoveConfirm(remove) };
            if (!mock) yield break;
            yield return new Job
            {
                Dark = true, Label = stem + "-installing", Build = (host, dark) =>
                {
                    var v = View(host, dark);
                    var catalog = AgesCatalog.LoadShipped();
                    var plan = AgesInstaller.PlanInstall(catalog, new[] { "com.twest.ages.destruct" }, AgesInstaller.ReadInstalled(),
                        AgesPackageSource.Detect(), Path.GetFullPath(Path.Combine(Application.dataPath, "..", "Packages")), _ => true);
                    var job = new InstallJob(catalog, plan, new StuckClient());
                    job.Start(EditorApplication.timeSinceStartup - 7);
                    v.JobOverride = job;
                    v.Refresh();
                }
            };
            yield return new Job
            {
                Dark = true, Label = stem + "-error-git", Build = (host, dark) =>
                {
                    var v = View(host, dark);
                    var catalog = AgesCatalog.LoadShipped();
                    var plan = AgesInstaller.PlanInstall(catalog, new[] { "com.twest.ages.destruct" }, AgesInstaller.ReadInstalled(),
                        AgesPackageSource.Detect(), Path.GetFullPath(Path.Combine(Application.dataPath, "..", "Packages")), _ => true);
                    var job = new InstallJob(catalog, plan, new FailingClient("Cannot perform upm operation: Unable to add package [https://github.com/twest0001/ages-unity.git?path=Packages/com.twest.ages.destruct]: No 'git' executable was found. Please install Git on your system then restart Unity and Unity Hub"));
                    job.Start(); job.Tick();
                    v.JobOverride = job;
                    v.Refresh();
                }
            };
        }

        sealed class StuckClient : IPackageClient
        {
            sealed class Op : IPackageOperation { public bool IsDone => false; public bool Succeeded => false; public string Error => null; }
            public IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove) => new Op();
        }

        sealed class FailingClient : IPackageClient
        {
            readonly string _error;
            public FailingClient(string error) { _error = error; }
            sealed class Op : IPackageOperation { public string E; public bool IsDone => true; public bool Succeeded => false; public string Error => E; }
            public IPackageOperation AddAndRemove(IReadOnlyList<string> add, IReadOnlyList<string> remove) => new Op { E = _error };
        }

        static string Arg(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, name);
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : "";
        }

        static IEnumerable<Job> InspectorJobs()
        {
            var packages = Arg("-agesShotPackages").Split(new[] { ',' }, StringSplitOptions.RemoveEmptyEntries);
            const BindingFlags F = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;
            var typeField = typeof(CustomEditor).GetField("m_InspectedType", F);
            foreach (var editor in TypeCache.GetTypesDerivedFrom<AgesInspector>().OrderBy(t => t.FullName))
            {
                if (editor.IsAbstract) continue;
                foreach (var a in editor.GetCustomAttributes<CustomEditor>(false))
                {
                    if (!(typeField?.GetValue(a) is Type inspected) || inspected.IsAbstract) continue;
                    string package = UnityEditor.PackageManager.PackageInfo.FindForAssembly(inspected.Assembly)?.name;
                    if (packages.Length > 0 && Array.IndexOf(packages, package) < 0) continue;
                    yield return new Job { Type = editor, Inspected = inspected, Dark = true };
                }
            }
        }

        /// <summary>Batch entry point.</summary>
        public static void CaptureDocs()
        {
            bool ok = true;
            foreach (var p in UnityEditor.PackageManager.PackageInfo.GetAllRegisteredPackages()
                         .Where(p => p.name.StartsWith("com.twest.ages")).OrderBy(p => p.name))
            {
                bool passed = AgesEditorAudit.Print(p.name);
                if (p.name == AgesStyles.PackageName) ok &= passed; // other packages: reported, not gating
            }
            ok &= OpenEachWindow();
            SessionState.SetBool(FailedKey, !ok);
            SessionState.SetBool(PendingKey, true);
            // Projects may enter Play mode without a domain reload, so register now too;
            // Hook() re-registers after a reload when one happens.
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
            EditorApplication.EnterPlaymode();
        }

        /// <summary>The editor.windows check: every [AgesCapture] and [AgesTool] window opens, builds and closes.</summary>
        public static bool OpenEachWindow()
        {
            bool ok = true;
            var types = TypeCache.GetTypesWithAttribute<AgesCaptureAttribute>()
                .Concat(TypeCache.GetMethodsWithAttribute<AgesToolAttribute>().Select(m => m.ReturnType))
                .Where(t => typeof(AgesWindow).IsAssignableFrom(t) && !t.IsAbstract).Distinct();
            foreach (var t in types)
            {
                try
                {
                    var w = (AgesWindow)EditorWindow.GetWindow(t);
                    var probe = new VisualElement();
                    w.BuildInto(probe);
                    int count = probe.Query<VisualElement>().ToList().Count;
                    w.Close();
                    Debug.Log($"AGES-PASS editor.windows {t.Name}: opened, built {count} elements, closed");
                }
                catch (Exception e)
                {
                    ok = false;
                    Debug.LogError($"AGES-FAIL editor.windows {t.Name}: {e}");
                }
            }
            return ok;
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(PendingKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            if (s_Jobs == null)
            {
                s_Jobs = new List<Job>();
                bool fixes = SessionState.GetString(ModeKey, "") == "fixes";
                if (SessionState.GetString(ModeKey, "") == "fixshots")
                    foreach (var m in TypeCache.GetMethodsWithAttribute<AgesFixShotAttribute>().OrderBy(m => m.Name))
                        s_Jobs.Add(new Job { Type = m.DeclaringType, Dark = true, Shot = m });
                bool hubInstall = SessionState.GetString(ModeKey, "") == "hubinstall";
                if (hubInstall) s_Jobs.AddRange(HubInstallJobs());
                var wanted = Arg("-agesShotWindows").Split(new[] { ',' }, StringSplitOptions.RemoveEmptyEntries);
                foreach (var t in hubInstall ? new List<Type>() : TypeCache.GetTypesWithAttribute<AgesCaptureAttribute>().OrderBy(t => t.Name).ToList())
                {
                    var attr = t.GetCustomAttribute<AgesCaptureAttribute>();
                    if (fixes && Array.IndexOf(wanted, attr.Name ?? t.Name) < 0) continue;
                    foreach (bool dark in new[] { true, false })
                    {
                        if (fixes && !dark) continue;
                        s_Jobs.Add(new Job { Type = t, Attr = attr, Dark = dark });
                    }
                }
                if (fixes) s_Jobs.AddRange(InspectorJobs());
                Directory.CreateDirectory(OutputFolder);
                Application.logMessageReceived += OnLog;
                s_Index = -1;
                Next();
                return;
            }
            if (++s_Frame < 12) return;
            if (s_Jobs[s_Index].Shot != null && s_ShotStage == 0)
            {
                Save("-before");
                try
                {
                    var list = s_Content?.Q<IssueList>();
                    foreach (var label in s_ShotData.FixLabels)
                        if (list == null || !list.RunFixByLabel(label))
                        {
                            SessionState.SetBool(FailedKey, true);
                            Debug.Log($"AGES-FAIL editor.fixshot {s_ShotData.Name}: no fix button '{label}'");
                        }
                }
                catch (Exception e) { SessionState.SetBool(FailedKey, true); Debug.LogError($"AGES-FAIL editor.fixshot {s_ShotData.Name}: {e}"); }
                s_ShotStage = 1;
                s_Frame = 0;
                return;
            }
            Save(s_Jobs[s_Index].Shot != null ? "-after" : "");
            Next();
        }

        static void Next()
        {
            Teardown();
            s_Index++;
            s_Frame = 0;
            if (s_Index >= s_Jobs.Count)
            {
                bool failed = SessionState.GetBool(FailedKey, false);
                SessionState.EraseBool(PendingKey);
                SessionState.EraseString(ModeKey);
                EditorApplication.update -= Update;
                Application.logMessageReceived -= OnLog;
                Debug.Log($"AGES capture finished: {s_Jobs.Count} images in {OutputFolder}");
                EditorApplication.Exit(failed ? 1 : 0);
                return;
            }
            var job = s_Jobs[s_Index];
            try { Setup(job); }
            catch (Exception e)
            {
                SessionState.SetBool(FailedKey, true);
                Debug.LogError($"AGES-FAIL editor.capture {job.Type.Name}: {e}");
            }
        }

        /// <summary>An exception thrown from AGES code while a window renders fails the run.</summary>
        static void OnLog(string message, string stack, LogType type)
        {
            if (type != LogType.Exception || stack == null || !stack.Contains("Ages.")) return;
            SessionState.SetBool(FailedKey, true);
            string window = s_Jobs != null && s_Index >= 0 && s_Index < s_Jobs.Count ? s_Jobs[s_Index].Type.Name : "?";
            Debug.Log($"AGES-FAIL editor.capture {window}: exception while rendering: {message}");
        }

        static void Setup(Job job)
        {
            int w = job.W > 0 ? job.W : job.Attr?.Width ?? (job.Shot != null ? 520 : job.Build != null ? 980 : 440), h = job.H > 0 ? job.H : job.Attr?.Height ?? (job.Build != null ? 1100 : 900);
            s_ShotStage = 0;
            s_ShotData = job.Shot != null ? (AgesFixShot)job.Shot.Invoke(null, null) : null;
            s_CropHeight = 0;
            s_Content = null;
            s_Rt = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32) { name = "AGES capture" };
            s_Rt.Create();
            s_Panel = ScriptableObject.CreateInstance<PanelSettings>();
            s_Panel.targetTexture = s_Rt;
            s_Panel.themeStyleSheet = AssetDatabase.LoadAssetAtPath<ThemeStyleSheet>(TssPath);
            s_Panel.scaleMode = PanelScaleMode.ConstantPixelSize;
            s_Panel.scale = 1;
            s_Panel.clearColor = true;
            s_Panel.colorClearValue = job.Dark ? new Color32(56, 56, 56, 255) : new Color32(200, 200, 200, 255);

            s_Go = new GameObject("AGES capture");
            var doc = s_Go.AddComponent<UIDocument>();
            doc.panelSettings = s_Panel;

            var host = new VisualElement();
            host.style.width = w;
            host.style.height = h;
            var editorSheet = EditorCommonSheet(job.Dark);
            if (editorSheet != null) host.styleSheets.Add(editorSheet);
            host.AddToClassList(job.Dark ? "unity-theme-dark" : "unity-theme-light");

            AgesWindow.s_ThemeOverride = job.Dark;
            try
            {
                if (s_ShotData != null) BuildShot(host, job.Dark);
                else if (job.Build != null) { job.Build(host, job.Dark); s_Content = host; }
                else if (job.Inspected != null) BuildInspector(job, host);
                else
                {
                    var window = (AgesWindow)ScriptableObject.CreateInstance(job.Type);
                    window.BuildInto(host);
                }
            }
            finally { AgesWindow.s_ThemeOverride = null; }
            doc.rootVisualElement.Add(host);
        }

        static void BuildShot(VisualElement host, bool dark)
        {
            s_Target = null; // the scenario owns the object and cleans it up
            s_Editor = UnityEditor.Editor.CreateEditor(s_ShotData.Target);
            var header = new Label(ObjectNames.NicifyVariableName(s_ShotData.Target.GetType().Name));
            header.style.unityFontStyleAndWeight = FontStyle.Bold;
            header.style.paddingLeft = header.style.paddingTop = header.style.paddingBottom = 6;
            header.style.fontSize = 13;
            host.style.backgroundColor = dark ? (Color)new Color32(56, 56, 56, 255) : (Color)new Color32(200, 200, 200, 255);
            host.Add(header);
            var body = s_Editor.CreateInspectorGUI();
            body.style.flexGrow = 0;
            body.style.minHeight = 0;
            body.style.marginLeft = body.style.marginRight = 6;
            body.Bind(s_Editor.serializedObject);
            host.Add(body);
            s_Content = host;
        }

        /// <summary>An inspector as the Inspector window shows it: a header with the type name, then the inspector.</summary>
        static void BuildInspector(Job job, VisualElement host)
        {
            var inspected = job.Inspected;
            if (typeof(ScriptableObject).IsAssignableFrom(inspected)) s_Target = ScriptableObject.CreateInstance(inspected);
            else if (typeof(Component).IsAssignableFrom(inspected))
            {
                var go = new GameObject(inspected.Name) { hideFlags = HideFlags.HideAndDontSave };
                var component = go.AddComponent(inspected);
                if (component == null) // a RequireComponent on an abstract type such as Renderer
                {
                    go.AddComponent<MeshRenderer>();
                    component = go.AddComponent(inspected);
                }
                s_Target = component;
            }
            else throw new InvalidOperationException($"{inspected.Name} is neither a component nor a ScriptableObject");
            s_Editor = UnityEditor.Editor.CreateEditor(s_Target, job.Type);

            var header = new Label(ObjectNames.NicifyVariableName(inspected.Name));
            header.style.unityFontStyleAndWeight = FontStyle.Bold;
            header.style.paddingLeft = header.style.paddingTop = header.style.paddingBottom = 6;
            header.style.fontSize = 13;
            host.style.backgroundColor = job.Dark ? (Color)new Color32(56, 56, 56, 255) : (Color)new Color32(200, 200, 200, 255);
            host.Add(header);
            var body = s_Editor.CreateInspectorGUI();
            body.style.flexGrow = 0;
            body.style.minHeight = 0;
            body.style.marginLeft = body.style.marginRight = 6;
            body.Bind(s_Editor.serializedObject);
            host.Add(body);
            s_Content = host;
        }

        static void Save(string suffix = "")
        {
            var job = s_Jobs[s_Index];
            if (s_Rt == null) return;
            var prev = RenderTexture.active;
            RenderTexture.active = s_Rt;
            int cropped = s_Rt.height;
            if (s_Content != null)
            {
                float bottom = 0f;
                float top = s_Content.worldBound.y;
                foreach (var e in s_Content.Query<VisualElement>().ToList())
                    if (e.resolvedStyle.display != DisplayStyle.None && e.worldBound.height > 0)
                        bottom = Mathf.Max(bottom, e.worldBound.yMax - top);
                cropped = Mathf.Clamp(Mathf.CeilToInt(bottom) + 12, 80, s_Rt.height);
            }
            var tex = new Texture2D(s_Rt.width, cropped, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, s_Rt.height - cropped, s_Rt.width, cropped), 0, 0);
            tex.Apply();
            RenderTexture.active = prev;
            string name = job.Shot != null ? s_ShotData.Name + suffix + (job.Dark ? "-dark" : "-light") + ".png" : job.Label != null ? job.Label + (job.Dark ? "-dark" : "-light") + ".png" : (job.Inspected != null ? "inspector-" + job.Inspected.Name : job.Attr.Name ?? job.Type.Name) + (job.Dark ? "-dark" : "-light") + ".png";
            string path = Path.Combine(OutputFolder, name);
            File.WriteAllBytes(path, tex.EncodeToPNG());
            var mid = (Color32)tex.GetPixel(tex.width / 2, tex.height / 2);
            UnityEngine.Object.DestroyImmediate(tex);
            Debug.Log($"AGES-PASS editor.capture {name} ({s_Rt.width}x{s_Rt.height}, centre pixel {mid.r},{mid.g},{mid.b})");
        }

        static void Teardown()
        {
            if (s_Editor != null) UnityEngine.Object.DestroyImmediate(s_Editor);
            if (s_Target != null)
            {
                if (s_Target is Component c) UnityEngine.Object.DestroyImmediate(c.gameObject);
                else UnityEngine.Object.DestroyImmediate(s_Target);
            }
            s_Editor = null;
            s_Target = null;
            s_Content = null;
            if (s_ShotData != null) { s_ShotData.Cleanup?.Invoke(); s_ShotData = null; }
            if (s_Go != null) UnityEngine.Object.DestroyImmediate(s_Go);
            if (s_Panel != null) UnityEngine.Object.DestroyImmediate(s_Panel);
            if (s_Rt != null) { s_Rt.Release(); UnityEngine.Object.DestroyImmediate(s_Rt); }
            s_Go = null;
            s_Panel = null;
            s_Rt = null;
        }

        /// <summary>The editor's common UI Toolkit stylesheet for a skin, so editor controls look as in a window.</summary>
        static StyleSheet EditorCommonSheet(bool dark)
        {
            string skin = dark ? "Dark" : "Light";
            var util = typeof(EditorWindow).Assembly.GetType("UnityEditor.UIElements.UIElementsEditorUtility");
            if (util != null)
            {
                const BindingFlags F = BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public;
                foreach (string m in new[] { $"GetCommon{skin}StyleSheet" })
                    if (util.GetMethod(m, F, null, Type.EmptyTypes, null)?.Invoke(null, null) is StyleSheet s1) { Log(m); return s1; }
                foreach (string f in new[] { $"s_DefaultCommon{skin}StyleSheet" })
                {
                    var field = util.GetField(f, F);
                    if (field?.GetValue(null) is StyleSheet s2) { Log(f); return s2; }
                    var prop = util.GetProperty(f, F);
                    if (prop?.GetValue(null) is StyleSheet s3) { Log(f); return s3; }
                }
            }
            foreach (string p in new[] { $"StyleSheets/Generated/DefaultCommon{skin}_inter.uss.asset", $"StyleSheets/Generated/DefaultCommon{skin}.uss.asset" })
                if (EditorGUIUtility.Load(p) is StyleSheet s4) { Log(p); return s4; }
            Debug.LogWarning("AGES capture: the editor's common stylesheet was not found; editor controls use the runtime theme.");
            return null;
        }

        static void Log(string source) => Debug.Log($"AGES capture: editor stylesheet from {source}");
    }
}
