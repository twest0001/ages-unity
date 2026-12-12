// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UIElements;

namespace Ages.Gi.Editor
{
    /// <summary>
    /// Live view of every camera's surface cache and radiance cache: budgets used,
    /// the capture atlases, and what is stopping GI from working.
    /// </summary>
    public sealed class AgesGiDebuggerWindow : AgesWindow
    {
        const string Docs = "Packages/com.twest.ages.gi/Documentation~/index.md";

        protected override string SystemName => GiSystem.Name;
        protected override string SystemPackage => GiSystem.Package;
        protected override string DocsUrl => Docs;
        protected override int RefreshMs => 200;

        enum Atlas { Albedo, Normal, Emissive, Depth }

        StatsPanel _scene, _view;
        PopupField<string> _camera;
        EnumField _atlas;
        Image _image;
        readonly List<AgesGiViewInfo> _views = new List<AgesGiViewInfo>();
        string _issueKey;

        [AgesTool(GiSystem.Package, "GI Debugger", Description = "Surface cache atlases, probe counts and what is stopping GI")]
        [MenuItem("Window/AGES/Dynamic Global Illumination/Debugger")]
        public static void Open()
        {
            var window = GetWindow<AgesGiDebuggerWindow>();
            window.titleContent = new GUIContent("GI Debugger");
            window.minSize = new Vector2(360, 420);
        }

        protected override void BuildContent(VisualElement content)
        {
            var scene = new AgesSection("Scene", "gi-scene");
            _scene = new StatsPanel();
            scene.Add(_scene);
            content.Add(scene);

            var view = new AgesSection("Camera", "gi-view");
            _camera = new PopupField<string>("Camera", new List<string> { "" }, 0);
            _camera.RegisterValueChangedCallback(_ => Refresh());
            view.Add(_camera);
            _view = new StatsPanel();
            view.Add(_view);
            content.Add(view);

            var atlas = new AgesSection("Capture atlas", "gi-atlas");
            _atlas = new EnumField("Layer", Atlas.Albedo);
            _atlas.RegisterValueChangedCallback(_ => Refresh());
            atlas.Add(_atlas);
            _image = new Image { scaleMode = ScaleMode.ScaleToFit };
            _image.style.height = 256;
            atlas.Add(_image);
            content.Add(atlas);

            var recapture = new ToolbarButton(() => AgesGIWorld.Active?.RecaptureAll())
                { text = "Recapture", tooltip = "Capture every card again (after material changes)" };
            Toolbar.Add(recapture);
        }

        protected override void OnRefresh()
        {
            var world = AgesGIWorld.Active;
            _views.Clear();
            if (world != null) _views.AddRange(world.Views());

            if (world == null) _scene.ClearRows();
            else
            {
                _scene.Set("World", world.name);
                _scene.Set("Objects", world.InstanceCount.ToString());
                _scene.Set("Meshes", world.MeshCount.ToString());
            }

            var names = _views.Select(v => v.Camera != null ? v.Camera.name : "(destroyed)").ToList();
            if (names.Count == 0) names.Add("(none)");
            _camera.choices = names;
            if (!names.Contains(_camera.value)) _camera.SetValueWithoutNotify(names[0]);
            int index = Mathf.Max(0, names.IndexOf(_camera.value));

            if (index < _views.Count) Show(_views[index]);
            else
            {
                _view.ClearRows();
                _image.image = null;
            }
            UpdateIssues(world);
        }

        void Show(in AgesGiViewInfo v)
        {
            var s = v.Settings;
            var c = v.Counts;
            _view.Set("Cards wanted", v.Stats.cards_wanted.ToString());
            _view.Set("Cards in atlas", $"{v.Stats.cards_allocated} / {s.max_cards}");
            _view.Set("Cards captured", v.Stats.cards_captured.ToString());
            _view.Set("Cards dropped", v.Stats.cards_dropped.ToString(),
                      v.Stats.cards_dropped > 0 ? AgesStatus.Warn : (AgesStatus?)null);
            ulong texels = (ulong)s.atlas_width * s.atlas_height;
            _view.Set("Atlas used", texels > 0 ? $"{100.0 * c.atlas_texels_used / texels:F1} % of {s.atlas_width}x{s.atlas_height}" : "-");
            _view.Set("This frame", $"{c.capture_count} captures, {c.direct_count} direct, {c.indirect_count} indirect");
            _view.Set("Radiance probes", $"{v.Stats.probes_alive} / {s.max_probes}, {c.probe_trace_count} traced");
            _view.Set("Probes dropped", v.Stats.probes_dropped.ToString(),
                      v.Stats.probes_dropped > 0 ? AgesStatus.Warn : (AgesStatus?)null);

            var layer = (Atlas)_atlas.value;
            _image.image = layer == Atlas.Albedo ? v.Albedo : layer == Atlas.Normal ? v.Normal
                         : layer == Atlas.Emissive ? v.Emissive : v.Depth;
            _image.MarkDirtyRepaint();
        }

        void UpdateIssues(AgesGIWorld world)
        {
            var issues = AgesGiChecks.Scene(world).ToList();
            string key = string.Join("\n", issues.Select(i => i.Message));
            if (key == _issueKey) return;
            _issueKey = key;
            Issues.Set(issues);
        }
    }

    /// <summary>The reasons GI would show nothing, shared by the window and the inspectors.</summary>
    public static class AgesGiChecks
    {
        // Not inside the iterator: rendererDataList is a span.
        static void FindFeature(UniversalRenderPipelineAsset pipeline, out bool found, out bool deferred)
        {
            found = deferred = false;
            foreach (var data in pipeline.rendererDataList)
            {
                var renderer = data as UniversalRendererData;
                if (renderer == null) continue;
                bool here = renderer.rendererFeatures.Any(f => f is AgesGIRendererFeature && f.isActive);
                found |= here;
                deferred |= here && (renderer.renderingMode == RenderingMode.Deferred ||
                                     renderer.renderingMode == RenderingMode.DeferredPlus);
            }
        }

        public static IEnumerable<AgesIssue> Scene(AgesGIWorld world)
        {
            if (GiSystem.Error != null) yield return AgesIssue.Error(GiSystem.Error);
            if (world == null)
            {
                yield return AgesIssue.Warning("No enabled GI World in the open scenes. Add one to get global illumination.")
                    .WithFix("Add GI World", () => AgesGiMenus.CreateWorldObject());
                yield break;
            }
            if (AgesGIObject.Enabled.Count == 0)
            {
                if (!world.AutomaticObjects)
                    yield return AgesIssue.Warning("No mesh takes part in global illumination yet. Turn on automatic objects to include every mesh in the scene.", world)
                        .WithFix("Turn on automatic objects", () => AgesGiMenus.EnableAutomatic(world));
                else
                    yield return AgesIssue.Warning("Automatic objects is on, but no mesh qualifies. Check the layer mask, the minimum size and any GI Opt Out components.", world);
            }

            var pipeline = GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset;
            if (pipeline == null)
                yield return AgesIssue.Error("The active render pipeline is not URP.");
            else
            {
                FindFeature(pipeline, out bool found, out bool deferred);
                if (!found)
                    yield return AgesIssue.Error("No URP renderer has the AGES Global Illumination feature. Add it on the renderer asset.", pipeline)
                        .WithFix("Add to default renderer", () => AgesFixes.AddRendererFeature(AgesFixes.DefaultRendererData(), typeof(AgesGIRendererFeature)));
                else if (!deferred)
                    yield return AgesIssue.Warning("The renderer with the GI feature is not deferred: GI is computed but not composited.", pipeline)
                        .WithFix("Switch to Deferred", () => SetDeferred(pipeline));
            }
            if (world.Quality == null)
                yield return AgesIssue.Info("No quality asset: the library defaults are used. Create one to tune memory and speed.", world)
                    .WithCreateDefault(world, "quality", "Create quality asset");
            foreach (var issue in AgesGiSdf.Issues(world)) yield return issue;
            foreach (var issue in AgesGiSceneSetup.ProjectIssues()) yield return issue;
        }

        static void SetDeferred(UniversalRenderPipelineAsset pipeline)
        {
            foreach (var data in pipeline.rendererDataList)
            {
                var renderer = data as UniversalRendererData;
                if (renderer == null || !renderer.rendererFeatures.Any(f => f is AgesGIRendererFeature && f.isActive)) continue;
                var so = new SerializedObject(renderer);
                so.FindProperty("m_RenderingMode").intValue = (int)RenderingMode.Deferred;
                so.ApplyModifiedProperties();
            }
        }
    }
}
