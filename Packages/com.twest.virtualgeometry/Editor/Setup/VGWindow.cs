// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;

namespace VirtualGeometry.EditorTools
{
    /// <summary>One-click Virtual Geometry setup for the open scene or the whole project, and the project settings.</summary>
    public sealed class VGWindow : AgesWindow
    {
        public const string Package = "com.twest.virtualgeometry";

        protected override string Title => "Virtual Geometry";
        protected override string DocsUrl => "Packages/com.twest.virtualgeometry/README.md";
        protected override int RefreshMs => 2000;

        Label _result, _status;
        Button _scene, _project, _prefabs, _removeScene, _removeProject;
        VisualElement _skipped;
        bool _confirmProject;
        string _lastSummary;
        System.Collections.Generic.List<VGSkipped> _details = new System.Collections.Generic.List<VGSkipped>();

        [AgesTool(Package, "Virtual Geometry", Description = "Use virtual geometry for this scene or the whole project in one click.", Order = 10)]
        [MenuItem("Window/AGES/Virtual Geometry/Virtual Geometry")]
        public static void Open()
        {
            var w = GetWindow<VGWindow>();
            w.titleContent = new GUIContent("Virtual Geometry");
            w.minSize = new Vector2(360, 420);
        }

        [MenuItem("Tools/AGES/Virtual Geometry/Use For This Scene")]
        static void MenuScene() => RunConvert(false, null);

        [MenuItem("Tools/AGES/Virtual Geometry/Remove From This Scene")]
        static void MenuRemoveScene() => VGAuto.RemoveFromScene(SceneManager.GetActiveScene());

        protected override void BuildContent(VisualElement content)
        {
            var intro = new Label("Builds virtual geometry data for every large static mesh and adds a Virtual Geometry Renderer to the objects that use it. " +
                                  "Data is saved below " + VGProjectSettings.DataFolder + ". Skinned, tiny and alpha-tested meshes are left alone, and the window lists them with the reason.");
            intro.AddToClassList("ages-muted");
            intro.style.whiteSpace = WhiteSpace.Normal;
            content.Add(intro);

            var use = new AgesSection("Use Virtual Geometry", "vg-use");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            _scene = new Button(() => RunConvert(false, this)) { text = "Use VG for this scene", tooltip = "Convert the open scenes' eligible objects. One Undo step." };
            _scene.AddToClassList("ages-primary");
            _project = new Button(() => RunConvert(true, this)) { text = "Use VG for the whole project", tooltip = "Convert every prefab asset, then open, convert and save every scene under Assets." };
            _prefabs = new Button(() => RunPrefabs(this)) { text = "Use VG for prefab assets", tooltip = "Edit every prefab asset under Assets (nested prefabs and variants included). Prefab assets have no Undo; Remove undoes it." };
            row.Add(_scene);
            row.Add(_prefabs);
            row.Add(_project);
            use.Add(row);
            _result = new Label();
            _result.style.whiteSpace = WhiteSpace.Normal;
            use.Add(_result);
            _skipped = new VisualElement();
            use.Add(_skipped);
            content.Add(use);

            var remove = new AgesSection("Remove", "vg-remove");
            var rrow = new VisualElement();
            rrow.AddToClassList("ages-row");
            _removeScene = new Button(RemoveScene) { text = "Remove VG from this scene", tooltip = "Removes the renderers the setup added and shows the ordinary meshes again. Undoable." };
            _removeProject = new Button(RemoveProject) { text = "Remove VG from the whole project" };
            rrow.Add(_removeScene);
            rrow.Add(_removeProject);
            remove.Add(rrow);
            content.Add(remove);

            var debug = new AgesSection("Debug view", "vg-debug");
            var debugField = new EnumField("Scene view", VGSceneDebug.Get(VGSceneDebug.Target()))
            {
                tooltip = "Colors every open Scene view by clusters, triangles, level of detail, raster path or depth. None draws normally. The renderer asset is not edited. Also in the Scene view's overlay menu and under Tools > AGES > Virtual Geometry > Debug View.",
            };
            debugField.RegisterValueChangedCallback(e => VGSceneDebug.SetAll((VGDebugView)e.newValue));
            debug.Add(debugField);
            content.Add(debug);

            var settings = new AgesSection("Settings", "vg-settings");
            var s = VGProjectSettings.instance;
            var min = new IntegerField("Minimum triangles") { value = s.minTriangles, tooltip = "Meshes with fewer triangles stay ordinary meshes." };
            min.RegisterValueChangedCallback(e => { s.minTriangles = Mathf.Max(1, e.newValue); s.Persist(); Refresh(); });
            settings.Add(min);
            AddToggle(settings, "Static objects only", s.staticOnly, "Only objects marked Static are converted.", v => s.staticOnly = v);
            AddToggle(settings, "Add overrides to prefab instances in scenes", s.overridePrefabInstances, "Scene conversion also adds renderers to objects that belong to prefab instances, as prefab overrides. Off: convert the prefab assets instead.", v => s.overridePrefabInstances = v);
            AddToggle(settings, "Enable on new model imports", s.enableOnNewImports, "New models start with Enable Virtual Geometry ticked in the importer.", v => s.enableOnNewImports = v);
            AddToggle(settings, "Rebuild stale data automatically", s.autoRebuild, "Rebuild data when a model is reimported or a scene opens.", v => s.autoRebuild = v);
            content.Add(settings);

            _status = new Label();
            _status.AddToClassList("ages-muted");
            content.Add(_status);
        }

        static void AddToggle(VisualElement parent, string label, bool value, string tip, System.Action<bool> set)
        {
            var t = new Toggle(label) { value = value, tooltip = tip };
            t.RegisterValueChangedCallback(e => { set(e.newValue); VGProjectSettings.instance.Persist(); });
            parent.Add(t);
        }

        static void RunConvert(bool project, VGWindow window)
        {
            if (VGJobs.Busy) return;
            VGFeatureSetup.Install();
            var result = new VGResult();
            var scene = SceneManager.GetActiveScene();
            VGJobs.Start(project ? "Virtual Geometry: project" : "Virtual Geometry: scene",
                cancel => project ? ProjectConvert(result, cancel) : VGAuto.ConvertScene(scene, result, cancel),
                () => Finished(result, window));
        }

        static IEnumerator ProjectConvert(VGResult result, Func<bool> cancel)
        {
            var prefabs = VGAuto.ForEachProjectPrefab(true, result, cancel);
            while (prefabs.MoveNext()) yield return prefabs.Current;
            var scenes = VGAuto.ForEachProjectScene(true, result, cancel);
            while (scenes.MoveNext()) yield return scenes.Current;
        }

        static IEnumerator ProjectRemove(VGResult result, Func<bool> cancel)
        {
            var scenes = VGAuto.ForEachProjectScene(false, result, cancel);
            while (scenes.MoveNext()) yield return scenes.Current;
            var prefabs = VGAuto.ForEachProjectPrefab(false, result, cancel);
            while (prefabs.MoveNext()) yield return prefabs.Current;
        }

        static void RunPrefabs(VGWindow window)
        {
            if (VGJobs.Busy) return;
            VGFeatureSetup.Install();
            var result = new VGResult();
            VGJobs.Start("Virtual Geometry: prefabs", cancel => VGAuto.ForEachProjectPrefab(true, result, cancel), () => Finished(result, window));
        }

        static void Finished(VGResult result, VGWindow window)
        {
            string text = result.Summary();
            Debug.Log("[ages:vg] " + text);
            if (window != null) { window._details = result.details; window.Report(text); }
        }

        void RemoveScene()
        {
            int n = VGAuto.RemoveFromScene(SceneManager.GetActiveScene());
            Report(n == 0 ? "No generated renderers in this scene." : $"{n} removed from this scene. Ctrl+Z restores them.");
        }

        void RemoveProject()
        {
            if (!_confirmProject)
            {
                _confirmProject = true;
                _removeProject.text = "Click again to remove everything";
                return;
            }
            _confirmProject = false;
            _removeProject.text = "Remove VG from the whole project";
            if (VGJobs.Busy) return;
            var result = new VGResult();
            VGJobs.Start("Virtual Geometry: remove", cancel => ProjectRemove(result, cancel), () =>
            {
                int files = VGAuto.RemoveProjectData();
                Report($"{result.removed} renderers and {files} data files removed.");
            });
        }

        void Report(string text)
        {
            _lastSummary = text;
            Refresh();
        }

        protected override void OnRefresh()
        {
            bool busy = VGJobs.Busy;
            foreach (var b in new[] { _scene, _project, _prefabs, _removeScene, _removeProject }) b?.SetEnabled(!busy);
            if (_result != null) _result.text = busy ? "Working… see Window > General > Background Tasks to cancel." : _lastSummary ?? "";
            ShowSkipped();
            if (busy) return;
            var scene = SceneManager.GetActiveScene();
            int renderers = VGAuto.Renderers(scene).Count();
            _status.text = $"{renderers} Virtual Geometry Renderer{(renderers == 1 ? "" : "s")} in the active scene.";
            Issues.Set(CollectIssues(scene));
        }

        // One row per object left alone, with the reason; a click selects the object.
        void ShowSkipped()
        {
            if (_skipped == null || _skipped.userData == (object)_details) return;
            _skipped.userData = _details;
            _skipped.Clear();
            if (_details.Count == 0) return;
            var fold = new Foldout { text = $"{_details.Count} object{(_details.Count == 1 ? "" : "s")} left as ordinary meshes", value = false };
            foreach (var d in _details)
            {
                var obj = d.obj;
                var row = new Label($"{d.name}: {VGResult.Explain(d.why)}");
                row.style.whiteSpace = WhiteSpace.Normal;
                row.RegisterCallback<ClickEvent>(_ => { if (obj != null) { Selection.activeGameObject = obj; EditorGUIUtility.PingObject(obj); } });
                fold.Add(row);
            }
            _skipped.Add(fold);
        }

        static System.Collections.Generic.IEnumerable<AgesIssue> CollectIssues(Scene scene)
        {
            if (VGFeatureSetup.ActiveRenderer() == null)
                yield return AgesIssue.Warning("The active render pipeline is not URP. Set a URP asset in Project Settings > Graphics.");
            else if (!VGFeatureSetup.IsInstalled())
                yield return AgesIssue.Error("The Virtual Geometry renderer feature is missing from the active URP renderer.")
                    .WithFix("Add renderer feature", () => VGFeatureSetup.Install());
            var emptyEntries = Ages.EditorKit.AgesFixes.MissingRendererFeaturesIssue(VGFeatureSetup.ActiveRenderer());
            if (emptyEntries != null) yield return emptyEntries;
            int untextured = VGAuto.CountMissingTextures(scene);
            if (untextured == 0 && VGAuto.TextureSetMissing(scene))
                yield return AgesIssue.Warning("The texture set that the converted objects use is missing.").WithFix("Rebuild textures", () => VGAuto.RefreshMaterials(scene));
            if (untextured > 0)
                yield return AgesIssue.Warning($"{untextured} object{(untextured == 1 ? "" : "s")} draw without their material textures (converted by an older version).")
                    .WithFix("Add textures", () => VGAuto.RefreshMaterials(scene));
            int stale = VGAuto.CountStale(scene);
            if (stale > 0)
                yield return AgesIssue.Warning($"{stale} mesh{(stale == 1 ? "" : "es")} changed since the data was built.")
                    .WithFix("Rebuild", () => VGAuto.RebuildStale(scene));
        }
    }

    /// <summary>Keeps data fresh when a scene opens.</summary>
    [InitializeOnLoad]
    static class VGSceneWatcher
    {
        static VGSceneWatcher() => EditorSceneManager.sceneOpened += (scene, mode) =>
        {
            if (!VGProjectSettings.instance.autoRebuild || Application.isBatchMode) return;
            VGAuto.QueueStale(scene);
        };
    }
}
