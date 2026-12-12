// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.ShortcutManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Window > AGES > World Streaming > Scene Splitter: preview the cells, split the
    /// scene, build the proxies and read the report.
    /// </summary>
    [AgesCapture(820, 620, Name = "stream-splitter")]
    public sealed class SceneSplitterWindow : AgesWindow
    {
        const string Package = "com.twest.ages.stream";
        const string Prefs = "Ages.Stream.Splitter.";
        static readonly string[] s_Tabs = { "Preview", "Split", "Proxies", "Report" };

        protected override string SystemName => "stream";
        protected override string SystemPackage => Package;
        protected override string DocsUrl => "Packages/com.twest.ages.stream/Documentation~/editor.md";

        [SerializeField] SceneAsset _source;
        [SerializeField] StreamingSettings _settings;
        [SerializeField] StreamingLayout _layout;
        [SerializeField] int _tab;
        [SerializeField] SplitOptions _options = new SplitOptions();
        [SerializeField] ProxyBakeOptions _bake = new ProxyBakeOptions();

        VisualElement _page;
        StepRunner _runner;
        StatsPanel _previewStats, _bakeStats, _splitStats;
        SplitResult _last;
        Label _report;
        VisualElement _tabBar;

        [MenuItem("Window/AGES/World Streaming/Scene Splitter", priority = 50)]
        [AgesTool(Package, "Scene Splitter", Order = 10, Description = "Cut a scene into streaming cells and build proxies.")]
        public static void Open() => Open(-1);

        [MenuItem("Tools/AGES/World Streaming/Split Scene…")]
        static void OpenSplit() => Open(1);

        [MenuItem("Tools/AGES/World Streaming/Build Proxies")]
        static void OpenProxies() => Open(2);

        [Shortcut("AGES/World Streaming/Scene Splitter")]
        static void OpenShortcut() => Open();

        public static SceneSplitterWindow Open(int tab)
        {
            var w = GetWindow<SceneSplitterWindow>();
            w.titleContent = new GUIContent("Scene Splitter");
            w.minSize = new Vector2(420, 360);
            if (tab >= 0) w.Show(tab);
            return w;
        }

        /// <summary>Puts issues from elsewhere (Validate All) in the window's list.</summary>
        public void ShowIssues(List<AgesIssue> issues) => Issues?.Set(issues);

        public void Pick(SceneAsset source, StreamingSettings settings, StreamingLayout layout = null)
        {
            if (source != null) _source = source;
            if (settings != null) _settings = settings;
            if (layout != null) _layout = layout;
            if (Content != null) { Content.Clear(); BuildContent(Content); }
        }

        void OnEnable()
        {
            titleContent = new GUIContent("Scene Splitter");
            _source = _source != null ? _source : Load<SceneAsset>("source");
            _settings = _settings != null ? _settings : Load<StreamingSettings>("settings");
            _layout = _layout != null ? _layout : Load<StreamingLayout>("layout");
        }

        static T Load<T>(string key) where T : Object =>
            AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(EditorPrefs.GetString(Prefs + key + Application.dataPath, "")));

        static void Save(string key, Object o) =>
            EditorPrefs.SetString(Prefs + key + Application.dataPath, o != null ? AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(o)) : "");

        protected override void BuildContent(VisualElement content)
        {
            var top = new VisualElement();
            top.Add(Picker("Source scene", _source, v => { _source = v; Save("source", v); }));
            top.Add(Picker("Settings", _settings, v => { _settings = v; Save("settings", v); Validate(); }));
            content.Add(top);

            _tabBar = new Toolbar();
            for (int i = 0; i < s_Tabs.Length; i++)
            {
                int tab = i;
                var t = new ToolbarToggle { text = s_Tabs[i] };
                t.RegisterValueChangedCallback(_ => Show(tab));
                _tabBar.Add(t);
            }
            content.Add(_tabBar);

            _runner = new StepRunner();
            content.Add(_runner);
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.style.flexGrow = 1;
            _page = scroll.contentContainer;
            content.Add(scroll);
            Show(_tab);
            Validate();
        }

        ObjectField Picker<T>(string label, T value, System.Action<T> changed) where T : Object
        {
            var field = new ObjectField(label) { objectType = typeof(T), allowSceneObjects = false };
            field.SetValueWithoutNotify(value);
            field.RegisterValueChangedCallback(e => changed(e.newValue as T));
            return field;
        }

        void Show(int tab)
        {
            _tab = tab;
            for (int i = 0; i < _tabBar.childCount; i++) ((ToolbarToggle)_tabBar[i]).SetValueWithoutNotify(i == tab);
            _page.Clear();
            _previewStats = _bakeStats = _splitStats = null;
            _report = null;
            switch (tab)
            {
                case 0: PreviewPage(); break;
                case 1: SplitPage(); break;
                case 2: ProxyPage(); break;
                default: ReportPage(); break;
            }
        }

        bool Ready(out string why)
        {
            why = _source == null ? "Pick a source scene" : _settings == null ? "Pick Streaming Settings"
                : EditorApplication.isPlaying ? "Leave Play mode" : _runner.Busy ? "Busy" : null;
            if (why != null) ShowNotification(new GUIContent(why));
            return why == null;
        }

        void Validate()
        {
            if (Issues == null) return;
            var issues = new List<AgesIssue>();
            if (_settings != null) issues.AddRange(StreamingValidation.Settings(_settings));
            if (_last != null) issues.AddRange(_last.issues);
            Issues.Set(issues);
        }

        // ---- preview --------------------------------------------------------------

        void PreviewPage()
        {
            var help = new Label("Runs the collection and generation without writing files, and draws the cells in the Scene view.");
            help.AddToClassList("ages-muted");
            help.AddToClassList("ages-wrap-text");
            _page.Add(help);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            var preview = new Button(RunPreview) { text = "Preview" };
            preview.AddToClassList("ages-primary");
            row.Add(preview);
            row.Add(new Button(ClearPreview) { text = "Clear preview" });
            row.Add(new Button(SelectLargest) { text = "Select largest cell's objects" });
            _page.Add(row);
            _previewStats = new StatsPanel();
            _page.Add(_previewStats);
            FillPreview();
        }

        void RunPreview()
        {
            if (!Ready(out _)) return;
            ClearPreview();
            var result = new SplitResult();
            _runner.Run("Preview streaming cells", SceneSplitter.Run(_source, _settings, _options, result, previewOnly: true), cancelled =>
            {
                _last = result;
                if (result.success)
                {
                    CellViewState.Preview = result.layout;
                    CellViewState.Draw = true;
                }
                FillPreview();
                Validate();
            });
        }

        void ClearPreview()
        {
            if (CellViewState.Preview != null) DestroyImmediate(CellViewState.Preview);
            CellViewState.Preview = null;
            CellViewState.Selected.Clear();
            SceneView.RepaintAll();
        }

        void FillPreview()
        {
            if (_previewStats == null) return;
            _previewStats.ClearRows();
            var r = _last;
            if (r == null || !r.success) { _previewStats.Set("Preview", "not run yet", AgesStatus.Off); return; }
            _previewStats.Set("Objects", $"{r.units} ({r.spatialUnits} spatial, {r.units - r.spatialUnits} always loaded)");
            _previewStats.Set("Cells", r.cells.ToString());
            _previewStats.Set("References between objects", $"{r.references} ({r.clusters} clusters)");
            bool big = r.largestObjects > _options.maxObjectsPerCell || r.largestVertices > _options.maxVerticesPerCell;
            _previewStats.Set("Largest cell", $"{r.largestObjects} objects, {r.largestVertices} vertices" + (big ? " (activation spike risk)" : ""),
                              big ? AgesStatus.Warn : AgesStatus.Ok);
        }

        void SelectLargest()
        {
            if (_last == null || _source == null) return;
            var scene = SceneManager.GetSceneByPath(AssetDatabase.GetAssetPath(_source));
            if (!scene.isLoaded)
            {
                ShowNotification(new GUIContent("Open the source scene first"));
                return;
            }
            Selection.objects = _last.largestCellPaths.Select(p => ScenePaths.Find(scene, p)).Where(g => g != null).ToArray<Object>();
            SceneView.lastActiveSceneView?.FrameSelected();
        }

        // ---- split ----------------------------------------------------------------

        void SplitPage()
        {
            var folder = new TextField("Output folder") { value = _options.outputFolder, tooltip = "Empty = the folder in the settings." };
            folder.RegisterValueChangedCallback(e => _options.outputFolder = e.newValue.Trim());
            _page.Add(folder);

            var names = new List<string> { "First proxy layer", "None" };
            if (_settings != null) names.AddRange(_settings.proxyLayers.Select(p => p.name));
            var proxy = new PopupField<string>("Default proxy layer", names,
                                               Mathf.Clamp(_options.defaultProxyLayer + 2, 0, names.Count - 1))
            { tooltip = "For objects without a Stream Grid Override." };
            proxy.RegisterValueChangedCallback(_ => _options.defaultProxyLayer = proxy.index - 2);
            _page.Add(proxy);

            var register = new Toggle("Register in Build Settings")
            {
                value = _options.registerInBuildSettings,
                tooltip = "Players need the cell scenes in Build Settings. Writes ProjectSettings.",
            };
            register.RegisterValueChangedCallback(e => _options.registerInBuildSettings = e.newValue);
            _page.Add(register);

            var objects = new IntegerField("Warn: objects per cell") { value = _options.maxObjectsPerCell };
            objects.RegisterValueChangedCallback(e => _options.maxObjectsPerCell = Mathf.Max(1, e.newValue));
            _page.Add(objects);
            var vertices = new IntegerField("Warn: vertices per cell") { value = _options.maxVerticesPerCell };
            vertices.RegisterValueChangedCallback(e => _options.maxVerticesPerCell = Mathf.Max(1, e.newValue));
            _page.Add(vertices);

            var note = new Label("Splitting works on a copy: the source scene is not changed. Files it writes are not undoable; running it again with the same input changes nothing.");
            note.AddToClassList("ages-muted");
            note.AddToClassList("ages-wrap-text");
            _page.Add(note);
            _page.Add(new ConfirmButton("Split", () => Ready(out _)
                ? $"Confirm: write cell scenes under {(string.IsNullOrEmpty(_options.outputFolder) ? _settings.outputFolder : _options.outputFolder)}"
                : null, RunSplit));
            _splitStats = new StatsPanel();
            _page.Add(_splitStats);
            FillSplit();
        }

        void RunSplit()
        {
            if (!Ready(out _)) return;
            ClearPreview();
            var result = new SplitResult();
            _runner.Run("Split Scene", SceneSplitter.Run(_source, _settings, _options, result), cancelled =>
            {
                _last = result;
                if (result.success)
                {
                    _layout = result.layout;
                    Save("layout", _layout);
                    ShowNotification(new GUIContent($"Split into {result.cells} cells"));
                    Debug.Log($"[ages stream] split {_source.name}: {result.cells} cells, {result.scenesWritten} scenes written, " +
                              $"{result.scenesUnchanged} unchanged, {result.seconds:0.0} s", result.layout);
                }
                else ShowNotification(new GUIContent(cancelled ? "Split cancelled" : "Split failed: see the issues"));
                FillSplit();
                Validate();
            });
        }

        void FillSplit()
        {
            if (_splitStats == null) return;
            _splitStats.ClearRows();
            var r = _last;
            if (r == null || r.layoutPath == null) return;
            _splitStats.Set("Result", r.success ? "done" : "failed", r.success ? AgesStatus.Ok : AgesStatus.Error);
            _splitStats.Set("Cells / proxies", $"{r.cells} / {r.proxies}");
            _splitStats.Set("Scenes written / unchanged / deleted", $"{r.scenesWritten} / {r.scenesUnchanged} / {r.scenesDeleted}");
            _splitStats.Set("Persistent scene", r.persistentScenePath ?? "–");
            _splitStats.Set("Time", $"{r.seconds:0.0} s");
        }

        // ---- proxies ----------------------------------------------------------------

        void ProxyPage()
        {
            _page.Add(Picker("Layout", _layout, v => { _layout = v; Save("layout", v); }));
            var size = new FloatField("Leave out below (m)") { value = _bake.minSize, tooltip = "Renderers whose largest side is smaller are not merged." };
            size.RegisterValueChangedCallback(e => _bake.minSize = Mathf.Max(0, e.newValue));
            _page.Add(size);
            var mode = new Label("Merge: one submesh per material, no colliders or scripts. Simplify mode is not available yet.");
            mode.AddToClassList("ages-muted");
            mode.AddToClassList("ages-wrap-text");
            _page.Add(mode);
            _page.Add(new ConfirmButton("Build proxies", () =>
                _layout == null || _runner.Busy || EditorApplication.isPlaying ? null
                    : $"Confirm: build {_layout.proxies.Count} proxies", RunBake));
            _bakeStats = new StatsPanel();
            _page.Add(_bakeStats);
        }

        void RunBake()
        {
            var result = new ProxyBakeResult();
            _runner.Run("Build Proxies", ProxyBaker.Run(_layout, null, _bake, result), cancelled =>
            {
                Issues.Set(result.issues);
                ShowNotification(new GUIContent(result.success ? $"Built {result.built} proxies ({result.unchanged} unchanged)"
                                                : cancelled ? "Cancelled" : "Build failed: see the issues"));
                if (_bakeStats == null) return;
                _bakeStats.Set("Proxies", $"{result.proxies} ({result.built} built, {result.unchanged} unchanged, {result.empty} without a mesh)",
                               result.success ? AgesStatus.Ok : AgesStatus.Error);
                _bakeStats.Set("Vertices", result.vertices.ToString());
                _bakeStats.Set("Time", $"{result.seconds:0.0} s");
            });
        }

        // ---- report -------------------------------------------------------------------

        void ReportPage()
        {
            _page.Add(Picker("Layout", _layout, v => { _layout = v; Save("layout", v); Show(3); }));
            _report = new Label(_layout != null && !string.IsNullOrEmpty(_layout.splitReport) ? _layout.splitReport : "No report yet: split a scene.");
            _report.AddToClassList("ages-mono");
            _report.AddToClassList("ages-wrap-text");
            _report.selection.isSelectable = true;
            _page.Add(_report);
        }
    }

    /// <summary>The splitter's sibling-index paths ("000003/1/0") back to GameObjects.</summary>
    internal static class ScenePaths
    {
        public static GameObject Find(Scene scene, string path)
        {
            var parts = path.Split('/');
            var roots = scene.GetRootGameObjects();
            if (!int.TryParse(parts[0], out int i) || i >= roots.Length) return null;
            var t = roots[i].transform;
            for (int k = 1; k < parts.Length; k++)
            {
                if (!int.TryParse(parts[k], out int c) || c >= t.childCount) return null;
                t = t.GetChild(c);
            }
            return t.gameObject;
        }

        public static string Of(GameObject go)
        {
            var t = go.transform;
            var parts = new List<int>();
            for (; t.parent != null; t = t.parent) parts.Add(t.GetSiblingIndex());
            int root = System.Array.IndexOf(go.scene.GetRootGameObjects(), t.gameObject);
            var b = new System.Text.StringBuilder(root.ToString("d6"));
            for (int k = parts.Count - 1; k >= 0; k--) b.Append('/').Append(parts[k].ToString("d6"));
            return b.ToString();
        }
    }
}
