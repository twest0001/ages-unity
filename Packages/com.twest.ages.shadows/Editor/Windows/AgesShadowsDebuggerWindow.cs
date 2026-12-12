// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Shadows.Gpu;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Shadows.Editor
{
    /// <summary>
    /// Live pages, cache and pool numbers from the GPU feedback, and the library's
    /// dump of lights, cache entries and casters.
    /// </summary>
    [AgesCapture(900, 620, Name = "vsm-debugger")]
    public sealed class AgesShadowsDebuggerWindow : AgesWindow
    {
        protected override string SystemName => Vsm.Name;
        protected override string SystemPackage => Vsm.Package;
        protected override string DocsUrl => "docs/systems/vsm/EDITOR.md";
        protected override int RefreshMs => 250;

        enum Tab { Lights, CacheEntries, Casters, Dump }

        PlotView _plot;
        StatsPanel _stats;
        ListView _list;
        ToolbarToggle _caching;
        ToolbarMenu _cameraMenu;
        Label _picked;
        string _cameraChoices = "";
        [SerializeField] string camera = ""; // label of the chosen camera; empty: the main camera
        readonly List<string> _lines = new List<string>();
        readonly List<string> _shown = new List<string>();
        [SerializeField] Tab tab;
        string _search = "";
        uint _plotted;
        Camera _plottedCamera;
        int _requested, _cached, _invalidated, _empty;

        [AgesTool(Vsm.Package, "Virtual Shadow Maps Debugger", Description = "Pages, cache and pool, live.")]
        [MenuItem("Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger")]
        public static AgesShadowsDebuggerWindow Open() => GetWindow<AgesShadowsDebuggerWindow>("Virtual Shadow Maps");

        // The title is also the header, so it is set here for windows not opened through Open().
        void OnEnable() => titleContent = new GUIContent("Virtual Shadow Maps");

        protected override void BuildContent(VisualElement content)
        {
            _cameraMenu = new ToolbarMenu { text = "Camera", tooltip = "Whose pages and frame numbers are shown." };
            _cameraChoices = "";
            Toolbar.Add(_cameraMenu);
            var invalidate = new ToolbarButton(() =>
            {
                AgesShadowWorld.Active?.InvalidateAll();
                SceneView.RepaintAll();
                EditorApplication.QueuePlayerLoopUpdate();
            }) { text = "Invalidate all" };
            Toolbar.Add(invalidate);
            _caching = new ToolbarToggle { text = "Caching", value = true, tooltip = "Off renders every page each frame." };
            _caching.RegisterValueChangedCallback(e =>
            {
                if (AgesShadowWorld.Active != null) AgesShadowWorld.Active.CachingDisabled = !e.newValue;
                SceneView.RepaintAll();
            });
            Toolbar.Add(_caching);

            var top = new TwoPaneSplitView(0, 520, TwoPaneSplitViewOrientation.Horizontal) { style = { minHeight = 220, flexGrow = 1 } };
            var left = new VisualElement();
            var title = new Label("Pages per frame");
            title.AddToClassList("ages-muted");
            left.Add(title);
            _plot = new PlotView { MinY = 0, style = { flexGrow = 1 } };
            _requested = _plot.AddSeries("requested", AgesShadowWorld.HistoryLength);
            _cached = _plot.AddSeries("cached", AgesShadowWorld.HistoryLength);
            _invalidated = _plot.AddSeries("invalidated", AgesShadowWorld.HistoryLength);
            _empty = _plot.AddSeries("empty", AgesShadowWorld.HistoryLength);
            left.Add(_plot);
            top.Add(left);
            var right = new ScrollView(ScrollViewMode.Vertical);
            _stats = new StatsPanel();
            right.Add(_stats);
            top.Add(right);
            content.Add(top);

            var bar = new Toolbar();
            foreach (Tab t in Enum.GetValues(typeof(Tab)))
            {
                var toggle = new ToolbarToggle { text = ObjectNames.NicifyVariableName(t.ToString()), value = t == tab, name = t.ToString() };
                toggle.RegisterValueChangedCallback(e =>
                {
                    if (!e.newValue) { toggle.SetValueWithoutNotify(t == tab); return; }
                    tab = t;
                    foreach (var other in bar.Children().OfType<ToolbarToggle>())
                        other.SetValueWithoutNotify(other.name == tab.ToString());
                    Filter();
                });
                bar.Add(toggle);
            }
            AddSearch(bar, s => { _search = s; Filter(); });
            _picked = new Label();
            _picked.AddToClassList("ages-muted");
            bar.Add(_picked);
            bar.Q<ToolbarToggle>(nameof(Tab.Casters)).tooltip = "Click a caster to find it in the Hierarchy; double-click selects it.";
            content.Add(bar);

            _list = new ListView(_shown, 16, MakeRow, (e, i) => ((Label)e).text = _shown[i])
            {
                style = { flexGrow = 1, minHeight = 160 },
                selectionType = SelectionType.Single,
            };
            _list.AddToClassList("ages-mono");
            content.Add(_list);
        }

        VisualElement MakeRow()
        {
            var row = new Label();
            row.RegisterCallback<ClickEvent>(e => Pick(row.text, e.clickCount > 1));
            return row;
        }

        /// <summary>Pings the object behind a caster line; returns its renderer.</summary>
        internal Component Pick(string line, bool select)
        {
            var world = AgesShadowWorld.Active;
            if (world == null || !AgesCasterPicking.TryParse(line, out int caster, out int first, out int count)) return null;
            var found = AgesCasterPicking.Find(world.Registry.Records, first, count);
            _picked.text = found != null ? $"caster {caster}: {found.gameObject.name}" : $"caster {caster}: no scene object matches";
            if (found == null) return null;
            EditorGUIUtility.PingObject(found.gameObject);
            if (select) Selection.activeGameObject = found.gameObject;
            return found;
        }

        static string CameraLabel(Camera c) => c.cameraType == CameraType.SceneView ? "Scene view" : c.name;

        // The chosen camera, else the main one, else whichever rendered last.
        Camera ShownCamera(AgesShadowFrameDriver driver)
        {
            var cameras = driver.Cameras.Keys.Where(c => c != null).OrderBy(CameraLabel).ToList();
            var shown = cameras.FirstOrDefault(c => CameraLabel(c) == camera)
                        ?? (Camera.main != null && cameras.Contains(Camera.main) ? Camera.main : null)
                        ?? cameras.OrderByDescending(c => driver.Cameras[c].Frame).FirstOrDefault();
            _cameraMenu.text = shown != null ? "Camera: " + CameraLabel(shown) : "Camera";

            var choices = string.Join("\n", cameras.Select(CameraLabel).Distinct());
            if (choices != _cameraChoices)
            {
                _cameraChoices = choices;
                _cameraMenu.menu.MenuItems().Clear();
                foreach (var label in cameras.Select(CameraLabel).Distinct())
                    _cameraMenu.menu.AppendAction(label, _ => camera = label,
                        _ => label == camera ? DropdownMenuAction.Status.Checked : DropdownMenuAction.Status.Normal);
            }
            return shown;
        }

        protected override void OnRefresh()
        {
            var world = AgesShadowWorld.Active;
            var issues = AgesShadowsSetup.Validate();
            if (world == null)
            {
                _stats.Set("state", "idle");
                _lines.Clear();
                Filter();
                Issues.Set(issues);
                return;
            }
            _caching.SetValueWithoutNotify(!world.CachingDisabled);
            var s = world.Stats();
            var info = world.Driver.LastResources;
            uint dynamic = s.dynamic_caster_count;
            _stats.Set("state", "rendering", AgesStatus.Ok);
            _stats.Set("page pipeline", world.Pipeline != null ? "active" : "missing (native only)", world.Pipeline != null ? AgesStatus.Ok : AgesStatus.Warn);
            _stats.Set("caster backends", world.Backends.Length == 0 ? "none" : string.Join(", ", world.Backends.Select(b => b.Name)));
            if (info.max_physical_pages > 0 && s.last_feedback_frame > 0)
            {
                long used = info.max_physical_pages - Math.Max(0, s.last_free_physical_pages);
                _stats.Set("pool", $"{used:N0} / {info.max_physical_pages:N0} pages ({100.0 * used / info.max_physical_pages:0}%)",
                    s.last_free_physical_pages < 0 ? AgesStatus.Error : AgesStatus.Ok);
            }
            _stats.Set("resolution bias now", s.global_resolution_lod_bias.ToString("0.000"));
            bool overflow = (s.last_overflow_flags & AgesVsmH.AGES_VSM_OVERFLOW_PAGE_POOL) != 0;
            _stats.Set("overflow", s.last_overflow_flags == 0 ? "none" : $"0x{s.last_overflow_flags:x}", s.last_overflow_flags == 0 ? AgesStatus.Ok : AgesStatus.Warn);
            foreach (var kv in AgesShadowStatus.All())
            {
                if (kv.Key.cameraType != CameraType.Game && kv.Key.cameraType != CameraType.SceneView) continue;
                var e = kv.Value;
                _stats.Set("shadows on " + CameraLabel(kv.Key), e.State == AgesShadowCameraState.Applied ? "virtual shadow maps"
                    : e.State == AgesShadowCameraState.Hidden ? "rendered but not visible: " + e.Reason : $"{e.State}: {e.Reason}",
                    e.State == AgesShadowCameraState.Applied ? AgesStatus.Ok : AgesStatus.Warn);
            }
            _stats.Set("lights", s.light_count.ToString());
            _stats.Set("views", s.view_count.ToString());
            _stats.Set("cache entries", $"{s.cache_entry_count} ({s.unreferenced_entry_count} unused)");
            _stats.Set("casters", $"{s.caster_count:N0} (static {s.caster_count - dynamic:N0}, dynamic {dynamic:N0})");
            var shownCamera = ShownCamera(world.Driver);
            if (shownCamera != null)
            {
                var last = world.Driver.Cameras[shownCamera];
                _stats.Set("camera", $"{last.Width} × {last.Height}, frame {last.Frame}");
                _stats.Set("shadow maps", $"{last.ShadowMaps} full, {last.RasterViews} raster views");
                _stats.Set("local lights", $"{last.LocalLights} of {AgesVsmLocalLight.MaxProjected}");
                _stats.Set("invalidation items", $"{last.PreItems} before, {last.PostItems} after upload");
            }

            if (overflow)
            {
                var settings = FindSettings();
                if (settings != null)
                {
                    int more = Mathf.Min(16384, settings.maxPhysicalPages * 3 / 2);
                    issues.Add(AgesIssue.Warning("The page pool is full: some shadows are missing or coarser.", settings)
                        .WithFix($"Raise pool to {more:N0} pages", () => AgesUndo.Modify(settings, "Raise Page Pool", () => settings.maxPhysicalPages = more)));
                }
                else issues.Add(AgesIssue.Warning("The page pool is full: some shadows are missing or coarser."));
            }
            Issues.Set(issues);

            var history = world.History.Where(h => h.Camera == shownCamera).ToArray();
            uint newest = history.Length > 0 ? history[^1].Frame : 0;
            if (newest != _plotted || shownCamera != _plottedCamera)
            {
                _plotted = newest;
                _plottedCamera = shownCamera;
                _plot.SetValues(_requested, history.Select(h => (float)h.Requested).ToList());
                _plot.SetValues(_cached, history.Select(h => (float)(h.StaticCached + h.DynamicCached)).ToList());
                _plot.SetValues(_invalidated, history.Select(h => (float)h.Invalidated).ToList());
                _plot.SetValues(_empty, history.Select(h => (float)h.Empty).ToList());
            }

            _lines.Clear();
            _lines.AddRange(world.DebugDump().Split('\n', StringSplitOptions.RemoveEmptyEntries));
            Filter();
        }

        void Filter()
        {
            if (_list == null) return;
            string prefix = tab switch { Tab.Lights => "light ", Tab.CacheEntries => "entry ", Tab.Casters => "caster ", _ => "" };
            _shown.Clear();
            _shown.AddRange(_lines.Where(l => l.StartsWith(prefix, StringComparison.Ordinal) &&
                                              l.IndexOf(_search, StringComparison.OrdinalIgnoreCase) >= 0));
            if (_shown.Count == 0) _shown.Add(_lines.Count == 0 ? "Nothing yet: render a camera with an AGES Shadow Light." : "No matching lines.");
            _list.RefreshItems();
        }

        static AgesShadowSettings FindSettings()
        {
            var feature = AgesShadowsSetup.FindFeature(AgesShadowsSetup.ActiveRenderer());
            return feature != null ? feature.settings : null;
        }
    }
}
