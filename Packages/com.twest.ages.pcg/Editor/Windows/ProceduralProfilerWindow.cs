// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Pcg.Editor
{
    /// <summary>Where generation time goes: per node, and per frame for the whole world.</summary>
    [AgesCapture(900, 640, Name = "pcg-profiler")]
    internal sealed class ProceduralProfilerWindow : AgesWindow
    {
        struct Row
        {
            public int index;
            public string name;
            public Hash128 id;
            public double total;
            public long runs, cached, culled, elements;
        }

        [SerializeField] ProceduralGenerator _generator;

        PopupField<int> _pick;
        StatsPanel _totals;
        PlotView _plot;
        MultiColumnListView _list;
        Label _empty;
        List<ProceduralGenerator> _generators = new List<ProceduralGenerator>();
        readonly List<Row> _rows = new List<Row>();
        readonly Dictionary<uint, AgesPcgNodeStat> _baseline = new Dictionary<uint, AgesPcgNodeStat>();
        int _ms, _points;
        double _longest;
        long _lastPoints;
        (Hash128 graph, Hash128 node) _highlighted;

        protected override string SystemName => "pcg";
        protected override string SystemPackage => PcgEditorMenus.Package;
        protected override string DocsUrl => PcgEditorMenus.DocsUrl;
        protected override int RefreshMs => 250;

        internal int RowCount => _rows.Count;

        [AgesTool(PcgEditorMenus.Package, "Profiler", Order = 2)]
        static void OpenTool() => Open();

        public static ProceduralProfilerWindow Open(ProceduralGraphAsset graph = null)
        {
            var window = GetWindow<ProceduralProfilerWindow>("Procedural Profiler");
            window.minSize = new Vector2(420, 280);
            var target = GraphDebug.Target(graph);
            if (target != null) window._generator = target;
            window.Refresh();
            return window;
        }

        void OnEnable() => titleContent = new GUIContent("Procedural Profiler", AgesStyles.Icon("UnityEditor.ProfilerWindow"));

        void OnDisable() => Highlight(default, default);

        protected override void BuildContent(VisualElement content)
        {
            var sheet = AgesStyles.LoadUss(PcgEditorMenus.Package, "Editor/UI/PcgEditor.uss");
            if (sheet != null) content.styleSheets.Add(sheet);

            var pickers = new VisualElement();
            pickers.AddToClassList("ages-pcg-pickers");
            Func<int, string> name = i => i >= 0 && i < _generators.Count && _generators[i] != null ? _generators[i].name : "none";
            _pick = new PopupField<int>("Generator", new List<int> { 0 }, 0, name, name);
            _pick.RegisterValueChangedCallback(e =>
            {
                _generator = _generators[e.newValue];
                _baseline.Clear();
                Refresh();
            });
            pickers.Add(_pick);
            content.Add(pickers);

            Toolbar.Add(new Button(() => { if (_generator != null) _generator.Regenerate(); }) { text = "Regenerate" });
            Toolbar.Add(new Button(ResetBaseline) { text = "Reset", tooltip = "Count from now" });

            _empty = new Label("No Procedural Generator with a graph in the open scene.");
            _empty.AddToClassList("ages-pcg-empty");
            content.Add(_empty);

            _totals = new StatsPanel();
            content.Add(_totals);

            _plot = new PlotView { MinY = 0, Unit = " ms" };
            _plot.style.height = 110;
            _plot.style.flexGrow = 0;
            _plot.style.flexShrink = 0;
            _ms = _plot.AddSeries("generation per update", 240);
            content.Add(_plot);

            _list = new MultiColumnListView
            {
                fixedItemHeight = 18,
                showAlternatingRowBackgrounds = AlternatingRowBackground.ContentOnly,
                sortingMode = ColumnSortingMode.Custom,
                selectionType = SelectionType.Single,
                itemsSource = _rows,
            };
            _list.AddToClassList("ages-pcg-list");
            Add("Node", 190, true, r => r.name, r => r.index);
            Add("Total ms", 90, false, r => Inspection.Number(r.total), r => r.total);
            Add("Share", 90, false, null, r => r.total);
            Add("Runs", 60, false, r => r.runs.ToString("N0"), r => r.runs);
            Add("Cached", 60, false, r => r.cached.ToString("N0"), r => r.cached);
            Add("Culled", 60, false, r => r.culled.ToString("N0"), r => r.culled);
            Add("Elements out", 100, false, r => r.elements.ToString("N0"), r => r.elements);
            _list.columnSortingChanged += Sort;
            _list.selectionChanged += _ =>
            {
                int i = _list.selectedIndex;
                var report = _generator != null ? GraphImportReport.For(_generator.graph) : null;
                if (report != null && i >= 0 && i < _rows.Count) Highlight(report.graphId, _rows[i].id);
                else Highlight(default, default);
            };
            content.Add(_list);
        }

        readonly List<Func<Row, double>> _keys = new List<Func<Row, double>>();

        void Add(string title, float width, bool stretch, Func<Row, string> text, Func<Row, double> key)
        {
            int column = _list.columns.Count;
            if (column == 0) _keys.Clear();
            _keys.Add(key);
            _list.columns.Add(new Column
            {
                name = column.ToString(),
                title = title,
                width = width,
                stretchable = stretch,
                sortable = true,
                makeCell = () =>
                {
                    if (text == null) return Bar();
                    var label = new Label();
                    label.AddToClassList("ages-pcg-cell");
                    return label;
                },
                bindCell = (element, i) =>
                {
                    if (i < 0 || i >= _rows.Count) return;
                    if (text != null) ((Label)element).text = text(_rows[i]);
                    else element[0].style.width = Length.Percent((float)(_longest > 0 ? 100 * _rows[i].total / _longest : 0));
                },
            });
        }

        static VisualElement Bar()
        {
            var cell = new VisualElement();
            cell.style.justifyContent = Justify.Center;
            var fill = new VisualElement();
            fill.style.height = 10;
            fill.style.backgroundColor = new Color(0.18f, 0.55f, 0.91f);
            cell.Add(fill);
            return cell;
        }

        void Highlight(Hash128 graph, Hash128 node)
        {
            if (_highlighted.node != default) GraphDebug.StopHighlight(_highlighted.graph, _highlighted.node);
            _highlighted = (graph, node);
            if (node != default) GraphDebug.Highlight(graph, node);
        }

        void ResetBaseline()
        {
            _baseline.Clear();
            if (Inspection.TryResolve(_generator, out _, out var handle))
                foreach (var s in Inspection.Stats(handle)) _baseline[s.node_index] = s;
            Refresh();
        }

        void Sort()
        {
            var sort = _list.sortedColumns.FirstOrDefault();
            int column = sort != null && int.TryParse(sort.columnName, out int c) ? c : 1;
            bool descending = sort == null || sort.direction == SortDirection.Descending;
            var key = _keys[column];
            _rows.Sort((a, b) =>
            {
                int order = key(a).CompareTo(key(b));
                if (order == 0) order = a.index.CompareTo(b.index);
                return descending ? -order : order;
            });
            _list.RefreshItems();
        }

        protected override void OnRefresh()
        {
            if (_list == null) return; // the UI is not built yet
            _generators = GraphDebug.Generators(null).Where(g => g.graph != null).ToList();
            if (_generator == null || !_generators.Contains(_generator))
            {
                _generator = _generators.FirstOrDefault();
                _baseline.Clear();
            }
            _pick.choices = Enumerable.Range(0, _generators.Count).ToList();
            _pick.SetValueWithoutNotify(_generators.IndexOf(_generator));
            bool ready = Inspection.TryResolve(_generator, out var world, out var handle) &&
                         world.TryGetInfo(_generator, out var info);
            _empty.style.display = _generator == null ? DisplayStyle.Flex : DisplayStyle.None;
            if (!ready) { _rows.Clear(); _list.RefreshItems(); return; }
            world.TryGetInfo(_generator, out info);

            _totals.Set("State", StateName(info.state), info.state == 0 ? AgesStatus.Ok : AgesStatus.Warn);
            _totals.Set("Cells", $"{info.cells_generated:N0} generated, {info.cells_queued:N0} queued");
            _totals.Set("Instances", $"{info.instance_count:N0} in {info.batch_count:N0} batches");
            _totals.Set("Last generation", Inspection.Number(info.last_generation_ns / 1e6) + " ms");
            _totals.Set("Node errors", info.error_count.ToString(), info.error_count > 0 ? AgesStatus.Error : (AgesStatus?)null);

            var stats = world.Stats;
            _plot.Push(_ms, stats.points != _lastPoints ? (float)stats.milliseconds : 0);
            _lastPoints = stats.points;
            _points++;

            var graph = _generator.graph;
            var selected = _list.selectedIndex >= 0 && _list.selectedIndex < _rows.Count ? _rows[_list.selectedIndex].index : -1;
            _rows.Clear();
            foreach (var s in Inspection.Stats(handle))
            {
                _baseline.TryGetValue(s.node_index, out var b);
                var node = graph.nodes.FirstOrDefault(n => n.nodeIndex == (int)s.node_index);
                var row = new Row
                {
                    index = (int)s.node_index,
                    name = GraphImportReport.TitleOf(graph, (int)s.node_index),
                    id = node.id,
                    total = (s.total_ns - Math.Min(s.total_ns, b.total_ns)) / 1e6,
                    runs = s.executions - (long)b.executions,
                    cached = s.cache_hits - (long)b.cache_hits,
                    culled = s.culled - (long)b.culled,
                    elements = (long)(s.elements_out - Math.Min(s.elements_out, b.elements_out)),
                };
                _rows.Add(row);
            }
            _longest = _rows.Count > 0 ? _rows.Max(r => r.total) : 0;
            Sort();
            int index = _rows.FindIndex(r => r.index == selected);
            if (index >= 0) _list.SetSelectionWithoutNotify(new[] { index });
        }

        static string StateName(int state) => state switch
        {
            AgesPcgH.AGES_PCG_GEN_STATE_QUEUED => "queued",
            AgesPcgH.AGES_PCG_GEN_STATE_RUNNING => "generating",
            AgesPcgH.AGES_PCG_GEN_STATE_WAITING => "waiting for host queries",
            _ => "idle",
        };
    }
}
