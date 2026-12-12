// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Pcg.Editor
{
    /// <summary>The data a graph node produced, as a table: points and their attributes.</summary>
    [AgesCapture(1100, 620, Name = "pcg-data-inspector")]
    internal sealed class DataInspectorWindow : AgesWindow
    {
        public const int MaxRows = 50000;

        sealed class Field
        {
            public string title;
            public float width;
            public Func<int, string> text;
            public Func<int, double> number; // null: sort by text
        }

        [SerializeField] ProceduralGenerator _generator;
        [SerializeField] int _node = -1;
        [SerializeField] int _data;
        [SerializeField] int _cell;
        [SerializeField] string _filter = "";

        PopupField<int> _generatorPick, _nodePick, _dataPick, _cellPick;
        Label _summary, _empty;
        MultiColumnListView _list;

        List<ProceduralGenerator> _generators = new List<ProceduralGenerator>();
        List<AgesPcgCellKey> _cells = new List<AgesPcgCellKey>();
        List<DataItem> _items = new List<DataItem>();
        List<Field> _fields = new List<Field>();
        AgesPcgPoint[] _points = Array.Empty<AgesPcgPoint>();
        readonly List<int> _rows = new List<int>();
        int _rowCount;
        Vector3 _origin;
        string _signature, _columnKey;
        double _requested;

        protected override string SystemName => "pcg";
        protected override string SystemPackage => PcgEditorMenus.Package;
        protected override string DocsUrl => PcgEditorMenus.DocsUrl;
        protected override int RefreshMs => 500;

        /// <summary>Rows currently listed (tests).</summary>
        internal int RowCount => _rows.Count;
        internal string Csv => ToCsv();

        [AgesTool(PcgEditorMenus.Package, "Data Inspector", Order = 1)]
        static void OpenTool() => Open();

        public static DataInspectorWindow Open(ProceduralGraphAsset graph = null, Hash128 node = default)
        {
            var window = GetWindow<DataInspectorWindow>("Data Inspector");
            window.minSize = new Vector2(480, 240);
            if (graph != null) window.Watch(graph, node);
            return window;
        }

        void Watch(ProceduralGraphAsset graph, Hash128 node)
        {
            var target = GraphDebug.Target(graph);
            if (target != null) _generator = target;
            int index = Inspection.NodeIndex(graph, node);
            if (index >= 0) _node = index;
            _signature = null;
            Refresh();
        }

        internal void Watch(ProceduralGenerator generator, int node)
        {
            _generator = generator;
            _node = node;
            _data = 0;
            _signature = null;
            Refresh();
        }

        void OnEnable() => titleContent = new GUIContent("Data Inspector", AgesStyles.Icon("UnityEditor.ConsoleWindow"));

        void OnDisable()
        {
            Inspection.Release(this);
            SceneHighlight.Box = null;
        }

        protected override void BuildContent(VisualElement content)
        {
            var sheet = AgesStyles.LoadUss(PcgEditorMenus.Package, "Editor/UI/PcgEditor.uss");
            if (sheet != null) content.styleSheets.Add(sheet);
            _signature = _columnKey = null;

            var pickers = new VisualElement();
            pickers.AddToClassList("ages-pcg-pickers");
            _generatorPick = Picker(pickers, "Generator", i => i >= 0 && i < _generators.Count && _generators[i] != null
                ? _generators[i].name : "none", i => { _generator = _generators[i]; _node = -1; });
            _nodePick = Picker(pickers, "Node", NodeName, i => { _node = i; _data = 0; });
            _dataPick = Picker(pickers, "Data", DataName, i => _data = i);
            _cellPick = Picker(pickers, "Cell", CellName, i => _cell = i);
            content.Add(pickers);

            var search = AddSearch(Toolbar, text => { _filter = text; ApplyRows(); });
            search.SetValueWithoutNotify(_filter);
            Toolbar.Add(new Button(Regenerate) { text = "Regenerate", tooltip = "Run the generator again" });
            Toolbar.Add(new Button(FrameSelection) { text = "Frame", tooltip = "Frame the selected row in the Scene view" });
            Toolbar.Add(new Button(() => EditorGUIUtility.systemCopyBuffer = ToCsv()) { text = "Copy CSV" });

            _summary = new Label();
            _summary.AddToClassList("ages-muted");
            _summary.style.paddingLeft = 4;
            content.Add(_summary);

            _empty = new Label();
            _empty.AddToClassList("ages-pcg-empty");
            content.Add(_empty);

            _list = new MultiColumnListView
            {
                fixedItemHeight = 18,
                showAlternatingRowBackgrounds = AlternatingRowBackground.ContentOnly,
                sortingMode = ColumnSortingMode.Custom,
                selectionType = SelectionType.Single,
                horizontalScrollingEnabled = true,
            };
            _list.AddToClassList("ages-pcg-list");
            _list.columnSortingChanged += ApplyRows;
            _list.selectionChanged += _ => Highlight();
            content.Add(_list);
        }

        PopupField<int> Picker(VisualElement parent, string label, Func<int, string> name, Action<int> picked)
        {
            var field = new PopupField<int>(label, new List<int> { 0 }, 0, name, name);
            field.RegisterValueChangedCallback(e =>
            {
                picked(e.newValue);
                _signature = null;
                Refresh();
            });
            parent.Add(field);
            return field;
        }

        static void SetChoices(PopupField<int> field, IEnumerable<int> choices, int value)
        {
            field.choices = choices.ToList();
            field.SetValueWithoutNotify(value);
        }

        ProceduralGraphAsset Graph => _generator != null ? _generator.graph : null;

        string NodeName(int index)
        {
            return index >= 0 && Graph != null ? $"{index}: {GraphImportReport.TitleOf(Graph, index)}" : "none";
        }

        string DataName(int index)
        {
            if (index < 0 || index >= _items.Count) return "none";
            var item = _items[index];
            string pin = TryWorld(out var world, out _) ? PcgSystem.Text(world.Handle, item.pinLabel) : "";
            if (pin.Length > 0) pin += " · ";
            return $"{index}: {pin}{PortTypes.KindName((int)item.kind)} · {item.elements:N0}";
        }

        string CellName(int index)
        {
            if (index < 0 || index >= _cells.Count) return "first";
            var c = _cells[index];
            return c.grid_m == 0 ? "unbounded" : $"({c.x}, {c.y}, {c.z}) · {c.grid_m} m";
        }

        bool TryWorld(out ProceduralWorld world, out AgesPcgGenerator handle) =>
            Inspection.TryResolve(_generator, out world, out handle);

        void Regenerate()
        {
            if (_generator != null) _generator.Regenerate();
        }

        void Empty(string message)
        {
            _empty.text = message ?? "";
            _empty.style.display = message == null ? DisplayStyle.None : DisplayStyle.Flex;
            _list.style.display = message == null ? DisplayStyle.Flex : DisplayStyle.None;
            if (message == null) return;
            _summary.text = "";
            _rows.Clear();
            _signature = null;
        }

        protected override void OnRefresh()
        {
            if (_list == null) return; // the UI is not built yet
            _generators = GraphDebug.Generators(null).Where(g => g.graph != null).ToList();
            if (_generator == null || !_generators.Contains(_generator))
            {
                var selected = Selection.activeGameObject != null
                    ? Selection.activeGameObject.GetComponentInParent<ProceduralGenerator>() : null;
                _generator = _generators.Contains(selected) ? selected : _generators.FirstOrDefault();
                _node = -1;
            }
            SetChoices(_generatorPick, Enumerable.Range(0, _generators.Count), _generators.IndexOf(_generator));
            if (_generator == null) { Empty("No Procedural Generator with a graph in the open scene.\nDrag a procedural graph into the Scene to make one."); return; }
            if (!TryWorld(out var world, out var handle) || !world.TryGetInfo(_generator, out var info))
            {
                Empty("The generator is not registered yet. Press Regenerate.");
                return;
            }
            Inspection.RegisterNames(Graph);
            _origin = world.origin;

            var nodes = Graph.nodes.Select(n => n.nodeIndex).Where(i => i >= 0).OrderBy(i => i).ToList();
            if (!nodes.Contains(_node)) _node = DefaultNode(nodes);
            SetChoices(_nodePick, nodes, _node);
            if (_node < 0) { Empty("This graph has no nodes."); return; }
            if (Inspection.Keep(this, handle, _node)) _requested = 0;

            string signature = $"{handle.id}/{_node}/{_data}/{_cell}/{info.last_generation_ns}/{info.cells_generated}/{info.instance_count}/{info.state}";
            if (signature == _signature) return;

            _cells = Inspection.Cells(world, handle);
            _cell = Mathf.Clamp(_cell, 0, Mathf.Max(0, _cells.Count - 1));
            SetChoices(_cellPick, Enumerable.Range(0, Mathf.Max(1, _cells.Count)), _cell);
            AgesPcgCellKey? cell = _cells.Count > 0 ? _cells[_cell] : null;

            _items = Inspection.Data(handle, cell, _node);
            _data = Mathf.Clamp(_data, 0, Mathf.Max(0, _items.Count - 1));
            SetChoices(_dataPick, Enumerable.Range(0, Mathf.Max(1, _items.Count)), _data);
            if (_items.Count == 0)
            {
                // Data exists only for cells generated after the node was kept.
                bool idle = info.state == AgesPcgH.AGES_PCG_GEN_STATE_IDLE;
                if (idle && _requested == 0)
                {
                    _requested = EditorApplication.timeSinceStartup;
                    Regenerate();
                }
                Empty(idle && EditorApplication.timeSinceStartup - _requested > 3
                    ? "This node produced no data in this cell."
                    : "Waiting for generation…");
                return;
            }
            Empty(null);
            _signature = signature;
            Load(world, handle, cell);
        }

        int DefaultNode(List<int> nodes)
        {
            // The first spawner is usually what the user wants to see.
            foreach (int node in nodes)
                if (GraphImportReport.TitleOf(Graph, node).Contains("Spawner")) return node;
            return nodes.Count > 0 ? nodes[nodes.Count - 1] : -1;
        }

        unsafe void Load(ProceduralWorld world, AgesPcgGenerator handle, AgesPcgCellKey? cell)
        {
            var item = _items[_data];
            _rowCount = (int)Math.Min(item.elements, MaxRows);
            bool isPoints = item.kind == AgesPcgH.AGES_PCG_DATA_POINT;
            _points = isPoints ? Inspection.Points(handle, cell, _node, _data, _rowCount) : Array.Empty<AgesPcgPoint>();
            if (isPoints) _rowCount = _points.Length;

            _fields = new List<Field> { new Field { title = "#", width = 56, text = r => r.ToString(), number = r => r } };
            if (isPoints) AddPointFields();
            var origin = world.Handle;
            foreach (var column in Inspection.Attributes(origin, handle, cell, _node, _data))
            {
                var c = column;
                var bytes = Inspection.Values(handle, cell, _node, _data, c, _rowCount, out long rows);
                long At(int r) => rows == 1 ? 0 : r;
                string Text(int r) => At(r) < rows ? Inspection.Format(origin, c, bytes, At(r)) : "";
                bool numeric = c.type == AgesPcgH.AGES_PCG_ATTR_F32 || c.type == AgesPcgH.AGES_PCG_ATTR_F64 ||
                               c.type == AgesPcgH.AGES_PCG_ATTR_I32 || c.type == AgesPcgH.AGES_PCG_ATTR_I64;
                _fields.Add(new Field
                {
                    title = c.name,
                    width = Inspection.Size(c.type) > 8 ? 180 : 90,
                    text = Text,
                    number = numeric
                        ? r => double.TryParse(Text(r), System.Globalization.NumberStyles.Float,
                                               System.Globalization.CultureInfo.InvariantCulture, out var v) ? v : double.NaN
                        : null,
                });
            }

            _summary.text = $"{item.elements:N0} elements" + (item.elements > _rowCount ? $", first {_rowCount:N0} shown" : "") +
                            $" · bounds {item.bounds.size.x:0.#} × {item.bounds.size.y:0.#} × {item.bounds.size.z:0.#} m";
            BuildColumns();
            ApplyRows();
        }

        public Vector3 Position(in AgesPcgPoint p) =>
            new Vector3((float)p.transform.pos.x, (float)p.transform.pos.y, (float)p.transform.pos.z) - _origin;

        unsafe void AddPointFields()
        {
            void Vector(string title, Func<int, Vector3> get) => _fields.Add(new Field
            {
                title = title, width = 160,
                text = r => { var v = get(r); return $"{Inspection.Number(v.x)}, {Inspection.Number(v.y)}, {Inspection.Number(v.z)}"; },
                number = r => get(r).x,
            });
            void Scalar(string title, Func<int, double> get) => _fields.Add(new Field
            {
                title = title, width = 76, text = r => Inspection.Number(get(r)), number = get,
            });
            Vector("Position", r => Position(_points[r]));
            Vector("Rotation", r =>
            {
                var q = _points[r].transform.rot;
                return new Quaternion((float)q.x, (float)q.y, (float)q.z, (float)q.w).eulerAngles;
            });
            Vector("Scale", r =>
            {
                var s = _points[r].transform.scale;
                return new Vector3((float)s.x, (float)s.y, (float)s.z);
            });
            Scalar("Density", r => _points[r].density);
            Scalar("Steepness", r => _points[r].steepness);
            Scalar("Seed", r => _points[r].seed);
            _fields.Add(new Field
            {
                title = "Color", width = 140,
                text = r =>
                {
                    var p = _points[r];
                    return $"{Inspection.Number(p.color[0])}, {Inspection.Number(p.color[1])}, {Inspection.Number(p.color[2])}, {Inspection.Number(p.color[3])}";
                },
            });
        }

        void BuildColumns()
        {
            string key = string.Join("|", _fields.Select(f => f.title));
            if (key == _columnKey) return;
            _columnKey = key;
            _list.sortColumnDescriptions.Clear();
            _list.columns.Clear();
            for (int i = 0; i < _fields.Count; i++)
            {
                int index = i;
                var column = new Column
                {
                    name = index.ToString(),
                    title = _fields[i].title,
                    width = _fields[i].width,
                    minWidth = 40,
                    sortable = true,
                    makeCell = () =>
                    {
                        var label = new Label();
                        label.AddToClassList("ages-pcg-cell");
                        return label;
                    },
                    bindCell = (element, row) =>
                        ((Label)element).text = index < _fields.Count && row < _rows.Count ? _fields[index].text(_rows[row]) : "",
                };
                _list.columns.Add(column);
            }
        }

        bool Matches(int row)
        {
            for (int i = 1; i < _fields.Count; i++)
                if (_fields[i].text(row).IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0) return true;
            return false;
        }

        void ApplyRows()
        {
            if (_list == null) return;
            _rows.Clear();
            for (int r = 0; r < _rowCount; r++)
                if (string.IsNullOrEmpty(_filter) || Matches(r)) _rows.Add(r);
            var sort = _list.sortedColumns.FirstOrDefault();
            if (sort != null && int.TryParse(sort.columnName, out int c) && c < _fields.Count)
            {
                var field = _fields[c];
                if (field.number != null)
                {
                    var keys = _rows.ToDictionary(r => r, r => field.number(r));
                    _rows.Sort((a, b) => keys[a].CompareTo(keys[b]));
                }
                else
                {
                    var keys = _rows.ToDictionary(r => r, r => field.text(r));
                    _rows.Sort((a, b) => string.CompareOrdinal(keys[a], keys[b]));
                }
                if (sort.direction == SortDirection.Descending) _rows.Reverse();
            }
            _list.itemsSource = _rows;
            _list.RefreshItems();
        }

        string ToCsv()
        {
            static string Quote(string s) => s.IndexOfAny(new[] { ',', '"', '\n' }) < 0 ? s : "\"" + s.Replace("\"", "\"\"") + "\"";
            var csv = new StringBuilder();
            csv.AppendLine(string.Join(",", _fields.Select(f => Quote(f.title))));
            foreach (int row in _rows) csv.AppendLine(string.Join(",", _fields.Select(f => Quote(f.text(row)))));
            return csv.ToString();
        }

        Bounds? SelectedBounds()
        {
            int row = _list.selectedIndex;
            if (row >= 0 && row < _rows.Count && _rows[row] < _points.Length)
            {
                var p = _points[_rows[row]];
                var size = new Vector3(
                    (float)((p.bounds_max.x - p.bounds_min.x) * p.transform.scale.x),
                    (float)((p.bounds_max.y - p.bounds_min.y) * p.transform.scale.y),
                    (float)((p.bounds_max.z - p.bounds_min.z) * p.transform.scale.z));
                return new Bounds(Position(p), size);
            }
            if (_data >= 0 && _data < _items.Count)
            {
                var b = _items[_data].bounds;
                b.center -= _origin;
                return b;
            }
            return null;
        }

        void Highlight()
        {
            SceneHighlight.Box = _list.selectedIndex >= 0 ? SelectedBounds() : null;
            SceneView.RepaintAll();
        }

        void FrameSelection()
        {
            var bounds = SelectedBounds();
            if (bounds != null && SceneView.lastActiveSceneView != null)
                SceneView.lastActiveSceneView.Frame(bounds.Value, false);
        }
    }
}
