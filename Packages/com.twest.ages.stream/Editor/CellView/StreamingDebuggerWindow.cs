// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Unity.Collections;
using UnityEditor;
using UnityEditor.ShortcutManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Window > AGES > World Streaming > Streaming Debugger: a map of the cells and
    /// sources, the cell table, layer switches, loading performance and commands per
    /// frame. With no running world it shows the layout (layer sets) instead.
    /// </summary>
    [AgesCapture(1100, 680, Name = "stream-debugger")]
    public sealed class StreamingDebuggerWindow : AgesWindow
    {
        const string Package = "com.twest.ages.stream";

        protected override string SystemName => "stream";
        protected override string SystemPackage => Package;
        protected override string DocsUrl => "Packages/com.twest.ages.stream/Documentation~/editor.md";
        protected override int RefreshMs => 200;

        StreamingWorld _world, _hooked;
        StreamingLayout _layout;
        NativeArray<AgesStreamCellRuntime> _runtime;
        readonly List<int> _rows = new List<int>();
        string _filter = "";

        CellMapView _map;
        MultiColumnListView _table;
        StatsPanel _stats;
        PlotView _plot;
        VisualElement _layers, _empty, _main;
        int _commandSeries, _msSeries;
        readonly int[] _opCounts = new int[8];
        readonly List<Action> _layerRefresh = new List<Action>();
        int _layersBuiltFor = -1;

        [MenuItem("Window/AGES/World Streaming/Streaming Debugger", priority = 100)]
        [AgesTool(Package, "Streaming Debugger", Order = 20, Description = "Cells, sources, layers and load performance.")]
        public static void Open()
        {
            var w = GetWindow<StreamingDebuggerWindow>();
            w.titleContent = new GUIContent("Streaming Debugger");
            w.minSize = new Vector2(640, 360);
        }

        [Shortcut("AGES/World Streaming/Streaming Debugger")]
        static void OpenShortcut() => Open();

        void OnEnable() => titleContent = new GUIContent("Streaming Debugger");

        protected override void BuildContent(VisualElement content)
        {
            var pause = new ToolbarToggle { text = "Pause", tooltip = "Pause the editor (Space)", value = EditorApplication.isPaused };
            pause.RegisterValueChangedCallback(e => EditorApplication.isPaused = e.newValue);
            Toolbar.Add(pause);
            Toolbar.Add(new ToolbarButton(() => EditorApplication.Step()) { text = "Step", tooltip = "Advance one frame (.)" });
            rootVisualElement.RegisterCallback<KeyDownEvent>(e =>
            {
                if (e.keyCode == KeyCode.Space && EditorApplication.isPlaying) { pause.value = !pause.value; e.StopPropagation(); }
                else if (e.keyCode == KeyCode.Period && EditorApplication.isPlaying) { EditorApplication.Step(); e.StopPropagation(); }
            });

            _empty = new VisualElement();
            _empty.AddToClassList("ages-empty");
            _empty.Add(new Label("No streaming world or layout. Split a scene, or add a Streaming World and pick its layout."));
            _empty.Add(new Button(SceneSplitterWindow.Open) { text = "Split a scene…" });
            content.Add(_empty);

            _main = new TwoPaneSplitView(1, 420, TwoPaneSplitViewOrientation.Horizontal);
            _main.style.flexGrow = 1;
            content.Add(_main);

            _map = new CellMapView { picked = Pick };
            var left = new VisualElement();
            left.style.flexGrow = 1;
            left.Add(_map);
            _main.Add(left);

            var right = new VisualElement();
            right.style.minWidth = 300;
            _main.Add(right);

            var performance = new AgesSection("Performance", "stream.debugger.perf");
            _stats = new StatsPanel();
            performance.Add(_stats);
            _plot = new PlotView();
            _plot.style.height = 110; // the kit's 90 px chart plus its legend
            _commandSeries = _plot.AddSeries("commands / frame");
            _msSeries = _plot.AddSeries("executor ms");
            performance.Add(_plot);
            performance.style.flexShrink = 0;
            right.Add(performance);

            var layers = new AgesSection("Layers", "stream.debugger.layers");
            _layers = new VisualElement();
            layers.Add(_layers);
            layers.style.flexShrink = 0;
            right.Add(layers);

            var search = new ToolbarSearchField();
            search.RegisterValueChangedCallback(e => { _filter = e.newValue; Refresh(); });
            search.style.flexShrink = 0;
            right.Add(search);
            _table = new MultiColumnListView
            {
                fixedItemHeight = 18, selectionType = SelectionType.Single, itemsSource = _rows,
                sortingMode = ColumnSortingMode.Custom, showAlternatingRowBackgrounds = AlternatingRowBackground.ContentOnly,
            };
            // The table takes what the sections above and the log below leave.
            _table.style.flexGrow = 1;
            _table.style.flexBasis = 0;
            _table.style.minHeight = 100;
            Column("key", "Key", 130, i => _layout.cells[i].key.ToString("x16"), i => 0);
            Column("grid", "Grid", 60, i => GridName(_layout.cells[i].grid), i => _layout.cells[i].grid);
            Column("level", "Level", 40, i => Level(_layout.cells[i].level), i => _layout.cells[i].level);
            Column("state", "State", 70, i => StateText(i), i => _world != null ? (int)_world.GetCellState(i) : 0);
            Column("wanted", "Wanted", 60, i => Live(i, r => ((StreamLayerState)r.wanted).ToString()), i => Value(i, r => r.wanted));
            Column("pending", "Pending", 60, i => Live(i, r => OpName(r.pending_op)), i => Value(i, r => r.pending_op));
            Column("priority", "Priority", 60, i => Live(i, r => Number(r.priority)), i => Value(i, r => r.priority));
            Column("distance", "Distance m", 70, i => Live(i, r => Number(r.distance)), i => Value(i, r => r.distance));
            _table.selectionChanged += picked =>
            {
                foreach (var o in picked)
                    if (o is int i) { CellViewState.Selected.Clear(); CellViewState.Selected.Add(i); }
                _map.MarkDirtyRepaint();
                SceneView.RepaintAll();
            };
            _table.itemsChosen += chosen =>
            {
                foreach (var o in chosen)
                    if (o is int i && _layout != null)
                    {
                        var b = _layout.cells[i].bounds;
                        SceneView.lastActiveSceneView?.Frame(b, false);
                    }
            };
            _table.columnSortingChanged += () => Refresh();
            right.Add(_table);

            var log = new AgesSection("Log", "stream.debugger.log", false);
            var view = new LogView("stream");
            view.style.height = 160;
            log.Add(view);
            log.style.flexShrink = 0;
            right.Add(log);
        }

        void Column(string name, string title, float width, Func<int, string> text, Func<int, double> key)
        {
            var column = new Column
            {
                name = name, title = title, width = width, sortable = true,
                makeCell = () => { var l = new Label(); l.AddToClassList("ages-mono"); return l; },
            };
            column.bindCell = (e, row) =>
            {
                if (row < _rows.Count && _layout != null && _rows[row] < _layout.cells.Count) ((Label)e).text = text(_rows[row]);
            };
            _keys[name] = key;
            _table.columns.Add(column);
        }

        readonly Dictionary<string, Func<int, double>> _keys = new Dictionary<string, Func<int, double>>();

        string GridName(int g) => g < _layout.grids.Count ? _layout.grids[g].name : g.ToString();
        static string Level(int level) => level == int.MaxValue ? "always" : level.ToString();
        static string Number(float v) => float.IsInfinity(v) ? "–" : v.ToString("0.##");
        string StateText(int i) => _world != null && _world.IsCreated ? _world.GetCellState(i).ToString() : "–";
        string Live(int i, Func<AgesStreamCellRuntime, string> f) => _runtime.IsCreated && i < _runtime.Length ? f(_runtime[i]) : "–";
        double Value(int i, Func<AgesStreamCellRuntime, double> f) => _runtime.IsCreated && i < _runtime.Length ? f(_runtime[i]) : 0;

        static string OpName(uint op) => op switch
        {
            AgesStreamH.AGES_STREAM_OP_LOAD => "load",
            AgesStreamH.AGES_STREAM_OP_ACTIVATE => "activate",
            AgesStreamH.AGES_STREAM_OP_DEACTIVATE => "deactivate",
            AgesStreamH.AGES_STREAM_OP_UNLOAD => "unload",
            _ => "",
        };

        void Pick(int cell)
        {
            CellViewState.Selected.Clear();
            CellViewState.Selected.Add(cell);
            int row = _rows.IndexOf(cell);
            if (row >= 0) { _table.SetSelectionWithoutNotify(new[] { row }); _table.ScrollToItem(row); }
            _map.MarkDirtyRepaint();
            SceneView.RepaintAll();
        }

        protected override void OnRefresh()
        {
            _layout = CellViewState.CurrentLayout(out _world);
            Hook(_world);
            bool any = _layout != null;
            _empty.style.display = any ? DisplayStyle.None : DisplayStyle.Flex;
            _main.style.display = any ? DisplayStyle.Flex : DisplayStyle.None;
            if (!any) return;

            bool live = _world != null && _world.IsCreated;
            if (live)
            {
                if (!_runtime.IsCreated || _runtime.Length != _layout.cells.Count)
                {
                    if (_runtime.IsCreated) _runtime.Dispose();
                    _runtime = new NativeArray<AgesStreamCellRuntime>(_layout.cells.Count, Allocator.Persistent);
                }
                _world.ReadCells(_runtime);
            }
            else if (_runtime.IsCreated) _runtime.Dispose();

            _map.layout = _layout;
            _map.colorOf = live ? i => CellColors.State(_runtime[i], _world.GetCellState(i)) : (Func<int, Color>)null;
            _map.sources = live ? _world.LastSources : null;
            _map.shapes = live ? _world.LastShapes : null;
            _map.MarkDirtyRepaint();

            Rows(live);
            Stats(live);
            Layers(live);
        }

        void Rows(bool live)
        {
            _rows.Clear();
            for (int i = 0; i < _layout.cells.Count; i++)
            {
                // With a world: the cells it has anything to say about.
                if (live && _runtime[i].wanted == 0 && _runtime[i].pending_op == 0 && _world.GetCellState(i) == StreamLayerState.Unloaded
                    && !CellViewState.Selected.Contains(i)) continue;
                if (_filter.Length > 0)
                {
                    var c = _layout.cells[i];
                    string text = $"{c.key:x16} {GridName(c.grid)} {StateText(i)} {c.scenePath}";
                    if (text.IndexOf(_filter, StringComparison.OrdinalIgnoreCase) < 0) continue;
                }
                _rows.Add(i);
            }
            var sorted = _table.sortedColumns?.ToList();
            if (sorted != null && sorted.Count > 0)
                _rows.Sort((a, b) =>
                {
                    foreach (var s in sorted)
                    {
                        if (!_keys.TryGetValue(s.columnName, out var key)) continue;
                        int c = s.columnName == "key" ? _layout.cells[a].key.CompareTo(_layout.cells[b].key) : key(a).CompareTo(key(b));
                        if (c != 0) return s.direction == SortDirection.Ascending ? c : -c;
                    }
                    return a.CompareTo(b);
                });
            _table.RefreshItems();
        }

        void Stats(bool live)
        {
            if (!live)
            {
                _stats.Set("World", "not running (Play mode shows live state)", AgesStatus.Off);
                _stats.Set("Cells", _layout.cells.Count.ToString());
                _stats.Set("Proxies", _layout.proxies.Count.ToString());
                _stats.Set("Cooked layout", StatsPanel.Bytes(_layout.cookedLayout?.Length ?? 0));
                return;
            }
            var r = _world.LastResult;
            var e = _world.ExecutorStats;
            string[] perf = { "Good", "Slow", "Critical", "Immediate" };
            _stats.Set("World", "running", AgesStatus.Ok);
            _stats.Set("Streaming performance", perf[Mathf.Clamp(r.performance, 0, 3)],
                       r.performance == 0 ? AgesStatus.Ok : r.performance == 1 ? AgesStatus.Warn : AgesStatus.Error);
            _stats.Set("Blocking", _world.IsBlocking ? "yes" : "no", _world.IsBlocking ? AgesStatus.Warn : AgesStatus.Ok);
            _stats.Set("Cells wanted / loaded / active", $"{r.cells_wanted} / {r.cells_loaded} / {r.cells_activated}");
            _stats.Set("Loads in flight", r.loads_in_flight.ToString());
            _stats.Set("Proxies visible", r.proxies_visible.ToString());
            _stats.Set("Executor", $"{e.milliseconds:0.00} ms, {e.executed} run, {e.deferred} waiting");
            _stats.Set("Commands last frame", string.Join("  ", new[]
            {
                $"load {_opCounts[1]}", $"activate {_opCounts[2]}", $"deactivate {_opCounts[3]}", $"unload {_opCounts[4]}",
                $"proxy {_opCounts[5] + _opCounts[6] + _opCounts[7]}",
            }));
            _stats.Set("Resynced after swap", _world.LastResyncCount.ToString());
        }

        void Layers(bool live)
        {
            int key = _layout.GetHashCode() ^ (live ? _world.GetHashCode() : 0);
            if (key != _layersBuiltFor)
            {
                _layersBuiltFor = key;
                _layers.Clear();
                _layerRefresh.Clear();
                if (_layout.layers.Count == 0) _layers.Add(new Label("This layout has no layers.") { });
                for (int i = 0; i < _layout.layers.Count; i++)
                {
                    int index = i;
                    var layer = _layout.layers[i];
                    var row = new VisualElement();
                    row.AddToClassList("ages-row");
                    var name = new Label(layer != null ? layer.layerName : "(missing)");
                    name.AddToClassList("ages-grow");
                    row.Add(name);
                    var chip = new StatusChip();
                    row.Add(chip);
                    var set = new EnumField(layer != null ? layer.initialState : StreamLayerState.Activated) { tooltip = "Requested state (Play mode)" };
                    set.SetEnabled(live);
                    set.RegisterValueChangedCallback(e => _world.SetLayerState(index, (StreamLayerState)e.newValue));
                    row.Add(set);
                    _layers.Add(row);
                    _layerRefresh.Add(() =>
                    {
                        if (!live) { chip.Set(AgesStatus.Off, "initial " + (layer != null ? layer.initialState.ToString() : "?")); return; }
                        var state = _world.GetLayerState(index);
                        chip.Set(state == StreamLayerState.Activated ? AgesStatus.Ok : state == StreamLayerState.Loaded ? AgesStatus.Busy : AgesStatus.Off,
                                 state.ToString(), "Effective state (capped by parents)");
                    });
                }
            }
            foreach (var r in _layerRefresh) r();
        }

        void Hook(StreamingWorld world)
        {
            if (_hooked == world) return;
            if (_hooked != null) _hooked.CommandsIssued -= OnCommands;
            _hooked = world;
            if (_hooked != null) _hooked.CommandsIssued += OnCommands;
        }

        void OnCommands(IReadOnlyList<AgesStreamCommand> commands)
        {
            Array.Clear(_opCounts, 0, _opCounts.Length);
            foreach (var c in commands) _opCounts[Math.Min(c.op, 7)]++;
            _plot.Push(_commandSeries, commands.Count);
            _plot.Push(_msSeries, _hooked.ExecutorStats.milliseconds);
        }

        void OnDisable()
        {
            Hook(null);
            if (_runtime.IsCreated) _runtime.Dispose();
        }
    }
}
