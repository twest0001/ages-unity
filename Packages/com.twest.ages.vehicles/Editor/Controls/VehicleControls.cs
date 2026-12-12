// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Plot colours from the AGES stylesheet, resolved per element.</summary>
    sealed class Palette
    {
        static readonly CustomStyleProperty<Color>[] s_Names =
        {
            new CustomStyleProperty<Color>("--plot-1"), new CustomStyleProperty<Color>("--plot-2"),
            new CustomStyleProperty<Color>("--plot-3"), new CustomStyleProperty<Color>("--plot-4"),
            new CustomStyleProperty<Color>("--plot-5"), new CustomStyleProperty<Color>("--plot-6"),
        };
        static readonly CustomStyleProperty<Color> s_Grid = new CustomStyleProperty<Color>("--plot-grid");

        public readonly Color[] Series = { new Color(0.3f, 0.65f, 1), new Color(1, 0.65f, 0.2f), new Color(0.4f, 0.8f, 0.4f), new Color(0.85f, 0.5f, 0.9f), new Color(0.95f, 0.85f, 0.3f), new Color(1, 0.4f, 0.4f) };
        public Color Grid = new Color(0.5f, 0.5f, 0.5f, 0.35f);

        public Palette(VisualElement owner, Action changed)
        {
            owner.AddToClassList("ages-plot");
            owner.RegisterCallback<CustomStyleResolvedEvent>(e =>
            {
                for (int i = 0; i < Series.Length; i++)
                    if (e.customStyle.TryGetValue(s_Names[i], out var c)) Series[i] = c;
                if (e.customStyle.TryGetValue(s_Grid, out var g)) Grid = g;
                changed();
            });
        }
    }

    /// <summary>An x/y line chart with axis numbers, a legend, vertical markers and a live point.</summary>
    sealed class XYChart : VisualElement
    {
        struct Line { public string Name; public Vector2[] Points; public int Colour; }

        readonly List<Line> _lines = new List<Line>();
        readonly List<float> _markers = new List<float>();
        readonly VisualElement _area = new VisualElement();
        readonly VisualElement _legend = new VisualElement();
        readonly List<Label> _ticks = new List<Label>();
        readonly Palette _palette;
        readonly string _xUnit, _yUnit;
        Vector2 _max = Vector2.one;
        float _minY;
        Vector2? _point;

        public XYChart(string xUnit, string yUnit)
        {
            _xUnit = xUnit;
            _yUnit = yUnit;
            _area.AddToClassList("ages-vehicle-chart");
            _palette = new Palette(_area, () => { Legend(); _area.MarkDirtyRepaint(); });
            _area.generateVisualContent += Draw;
            for (int i = 0; i < 8; i++)
            {
                var l = new Label { pickingMode = PickingMode.Ignore };
                l.AddToClassList("ages-vehicle-chart__tick");
                _area.Add(l);
                _ticks.Add(l);
            }
            Add(_area);
            _legend.AddToClassList("ages-plot__legend");
            Add(_legend);
        }

        public void Set(IEnumerable<(string name, Vector2[] points, int colour)> lines, IEnumerable<float> markers = null)
        {
            _lines.Clear();
            _markers.Clear();
            if (markers != null) _markers.AddRange(markers);
            var max = Vector2.zero;
            float minY = 0;
            foreach (var (name, points, colour) in lines)
            {
                _lines.Add(new Line { Name = name, Points = points, Colour = colour });
                foreach (var p in points)
                {
                    max = Vector2.Max(max, p);
                    minY = Mathf.Min(minY, p.y);
                }
            }
            _minY = minY;
            _max = new Vector2(Nice(max.x), Nice(max.y));
            Ticks();
            Legend();
            _area.MarkDirtyRepaint();
        }

        /// <summary>A dot for the current operating point, or null.</summary>
        public void SetPoint(Vector2? point)
        {
            if (_point == point) return;
            _point = point;
            _area.MarkDirtyRepaint();
        }

        static float Nice(float v)
        {
            if (v <= 0) return 1;
            float step = Mathf.Pow(10, Mathf.Floor(Mathf.Log10(v)));
            foreach (float m in new[] { 1f, 2f, 2.5f, 5f, 10f })
                if (v <= m * step) return m * step;
            return v;
        }

        void Ticks()
        {
            for (int i = 0; i < 4; i++)
            {
                var y = _ticks[i];
                y.style.left = 3;
                y.style.top = Length.Percent(i * 25);
                y.text = $"{Mathf.Lerp(_max.y, _minY, i / 4f):0.##}" + (i == 0 ? " " + _yUnit : "");
                var x = _ticks[i + 4];
                x.style.bottom = 1;
                x.style.right = Length.Percent(75 - i * 25);
                x.text = $"{_max.x * (i + 1) / 4:0.##}" + (i == 3 ? " " + _xUnit : "");
            }
        }

        void Legend()
        {
            _legend.Clear();
            var seen = new HashSet<string>();
            foreach (var line in _lines)
            {
                if (!seen.Add(line.Name)) continue;
                var item = new VisualElement();
                item.AddToClassList("ages-plot__legend-item");
                var swatch = new VisualElement();
                swatch.AddToClassList("ages-plot__swatch");
                swatch.style.backgroundColor = _palette.Series[line.Colour % 6];
                item.Add(swatch);
                item.Add(new Label(line.Name));
                _legend.Add(item);
            }
        }

        void Draw(MeshGenerationContext ctx)
        {
            var r = _area.contentRect;
            if (r.width < 8 || r.height < 8) return;
            Vector2 At(Vector2 p) => new Vector2(p.x / _max.x * r.width, r.height - (p.y - _minY) / (_max.y - _minY) * r.height);
            var painter = ctx.painter2D;
            painter.lineWidth = 1;
            painter.strokeColor = _palette.Grid;
            painter.BeginPath();
            for (int i = 1; i < 4; i++)
            {
                painter.MoveTo(new Vector2(0, r.height * i / 4));
                painter.LineTo(new Vector2(r.width, r.height * i / 4));
                painter.MoveTo(new Vector2(r.width * i / 4, 0));
                painter.LineTo(new Vector2(r.width * i / 4, r.height));
            }
            foreach (float m in _markers)
            {
                float x = m / _max.x * r.width;
                for (float y = 0; y < r.height; y += 7)
                {
                    painter.MoveTo(new Vector2(x, y));
                    painter.LineTo(new Vector2(x, Mathf.Min(r.height, y + 3)));
                }
            }
            painter.Stroke();
            painter.lineWidth = 1.8f;
            painter.lineJoin = LineJoin.Round;
            foreach (var line in _lines)
            {
                if (line.Points.Length < 2) continue;
                painter.strokeColor = _palette.Series[line.Colour % 6];
                painter.BeginPath();
                painter.MoveTo(At(line.Points[0]));
                for (int i = 1; i < line.Points.Length; i++) painter.LineTo(At(line.Points[i]));
                painter.Stroke();
            }
            if (_point is Vector2 dot)
            {
                painter.fillColor = _palette.Series[5];
                painter.BeginPath();
                painter.Arc(At(dot), 4, 0, 360);
                painter.Fill();
            }
        }
    }

    /// <summary>A round gauge with a needle and a red band.</summary>
    sealed class Dial : VisualElement
    {
        const float Start = 150, Sweep = 240;
        readonly Label _value = new Label(), _unit = new Label();
        readonly Palette _palette;
        float _reading, _max = 1, _red = float.MaxValue;

        public Dial(string unit)
        {
            AddToClassList("ages-vehicle-dial");
            _palette = new Palette(this, MarkDirtyRepaint);
            _value.AddToClassList("ages-vehicle-dial__value");
            _unit.AddToClassList("ages-vehicle-dial__unit");
            _unit.text = unit;
            Add(_value);
            Add(_unit);
            generateVisualContent += Draw;
        }

        public void Set(float reading, float max, float red = float.MaxValue)
        {
            _value.text = reading.ToString("F0");
            if (Mathf.Approximately(_reading, reading) && Mathf.Approximately(_max, max) && Mathf.Approximately(_red, red)) return;
            _reading = reading;
            _max = Mathf.Max(1, max);
            _red = red;
            MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext ctx)
        {
            var r = contentRect;
            var centre = new Vector2(r.width * 0.5f, r.height * 0.6f);
            float radius = Mathf.Min(r.width * 0.45f, r.height * 0.55f);
            float Angle(float v) => Start + Sweep * Mathf.Clamp01(v / _max);
            var p = ctx.painter2D;
            p.lineWidth = 7;
            p.strokeColor = _palette.Grid;
            p.BeginPath();
            p.Arc(centre, radius, Start, Start + Sweep);
            p.Stroke();
            if (_red < _max)
            {
                p.strokeColor = _palette.Series[5];
                p.BeginPath();
                p.Arc(centre, radius, Angle(_red), Start + Sweep);
                p.Stroke();
            }
            p.strokeColor = _palette.Series[0];
            p.BeginPath();
            p.Arc(centre, radius, Start, Mathf.Max(Start + 0.5f, Angle(Mathf.Abs(_reading))));
            p.Stroke();
            float a = Angle(Mathf.Abs(_reading)) * Mathf.Deg2Rad;
            var tip = new Vector2(Mathf.Cos(a), Mathf.Sin(a));
            p.lineWidth = 2.5f;
            p.strokeColor = _palette.Series[1];
            p.BeginPath();
            p.MoveTo(centre + tip * (radius * 0.45f));
            p.LineTo(centre + tip * (radius + 4));
            p.Stroke();
        }
    }

    /// <summary>A named horizontal bar; centred bars grow left or right from the middle.</summary>
    sealed class Bar : VisualElement
    {
        readonly VisualElement _fill = new VisualElement();
        readonly Label _value = new Label();
        readonly bool _centred;

        public Bar(string name, bool centred = false)
        {
            _centred = centred;
            AddToClassList("ages-vehicle-bar");
            var label = new Label(name);
            label.AddToClassList("ages-vehicle-bar__name");
            Add(label);
            var track = new VisualElement();
            track.AddToClassList("ages-vehicle-bar__track");
            _fill.AddToClassList("ages-vehicle-bar__fill");
            track.Add(_fill);
            Add(track);
            _value.AddToClassList("ages-vehicle-bar__value");
            Add(_value);
        }

        public void Set(float fraction, string text)
        {
            if (_centred)
            {
                float f = Mathf.Clamp(fraction, -1, 1) * 50;
                _fill.style.left = Length.Percent(f < 0 ? 50 + f : 50);
                _fill.style.width = Length.Percent(Mathf.Abs(f));
            }
            else
            {
                _fill.style.left = 0;
                _fill.style.width = Length.Percent(Mathf.Clamp01(fraction) * 100);
            }
            _value.text = text;
        }
    }

    /// <summary>The tyre's horizontal force against its grip limit (friction circle).</summary>
    sealed class FrictionCircle : VisualElement
    {
        readonly Palette _palette;
        Vector2 _force; // right, forward; 1 = grip limit

        public FrictionCircle()
        {
            AddToClassList("ages-vehicle-circle");
            tooltip = "Tyre force against available grip: up is drive, down is braking, sideways is cornering.";
            _palette = new Palette(this, MarkDirtyRepaint);
            generateVisualContent += Draw;
        }

        public void Set(Vector2 force)
        {
            if ((force - _force).sqrMagnitude < 1e-4f) return;
            _force = force;
            MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext ctx)
        {
            var r = contentRect;
            var centre = new Vector2(r.width, r.height) * 0.5f;
            float radius = Mathf.Min(r.width, r.height) * 0.42f;
            var p = ctx.painter2D;
            p.lineWidth = 1;
            p.strokeColor = _palette.Grid;
            p.BeginPath();
            p.Arc(centre, radius, 0, 360);
            p.Stroke();
            p.BeginPath();
            p.MoveTo(centre - new Vector2(radius, 0));
            p.LineTo(centre + new Vector2(radius, 0));
            p.MoveTo(centre - new Vector2(0, radius));
            p.LineTo(centre + new Vector2(0, radius));
            p.Stroke();
            var tip = centre + new Vector2(_force.x, -_force.y) * radius;
            var colour = _force.magnitude > 0.95f ? _palette.Series[5] : _palette.Series[0];
            p.strokeColor = colour;
            p.lineWidth = 2;
            p.BeginPath();
            p.MoveTo(centre);
            p.LineTo(tip);
            p.Stroke();
            p.fillColor = colour;
            p.BeginPath();
            p.Arc(tip, 3.5f, 0, 360);
            p.Fill();
        }
    }

    /// <summary>A small text table; rows are rebuilt only when their count changes.</summary>
    sealed class Table : VisualElement
    {
        readonly List<Label[]> _rows = new List<Label[]>();
        readonly string[] _columns;

        public Table(params string[] columns)
        {
            _columns = columns;
            var head = Row();
            for (int i = 0; i < columns.Length; i++) head[i].text = columns[i];
            head[0].parent.AddToClassList("ages-vehicle-table__head");
        }

        Label[] Row()
        {
            var row = new VisualElement();
            row.AddToClassList("ages-vehicle-table__row");
            var cells = new Label[_columns.Length];
            for (int i = 0; i < cells.Length; i++)
            {
                cells[i] = new Label();
                cells[i].AddToClassList(i == 0 ? "ages-vehicle-table__name" : "ages-vehicle-table__cell");
                row.Add(cells[i]);
            }
            Add(row);
            return cells;
        }

        public void Set(IReadOnlyList<string[]> rows)
        {
            while (_rows.Count < rows.Count) _rows.Add(Row());
            while (_rows.Count > rows.Count)
            {
                _rows[_rows.Count - 1][0].parent.RemoveFromHierarchy();
                _rows.RemoveAt(_rows.Count - 1);
            }
            for (int r = 0; r < rows.Count; r++)
                for (int c = 0; c < _columns.Length; c++) _rows[r][c].text = rows[r][c];
        }
    }

    static class VehicleUI
    {
        public static void Style(VisualElement root)
        {
            var sheet = AgesStyles.LoadUss(VehicleSystem.Package, "Editor/UI/Vehicles.uss");
            if (sheet != null && !root.styleSheets.Contains(sheet)) root.styleSheets.Add(sheet);
        }

        /// <summary>
        /// A float field showing a serialized value in another unit (shown = stored / factor)
        /// and writing it back through the SerializedObject, so Undo and prefabs work.
        /// </summary>
        public static FloatField Converted(string label, SerializedObject so, string path, float factor, string tip)
        {
            var property = so.FindProperty(path);
            var field = new FloatField(label) { tooltip = tip, isDelayed = true };
            field.AddToClassList("unity-base-field__aligned");
            void Pull()
            {
                field.showMixedValue = property.hasMultipleDifferentValues;
                field.SetValueWithoutNotify((float)Math.Round(property.floatValue / factor, 4));
            }
            Pull();
            field.TrackPropertyValue(property, _ => Pull());
            field.RegisterValueChangedCallback(e =>
            {
                property.floatValue = e.newValue * factor;
                so.ApplyModifiedProperties();
            });
            return field;
        }
    }
}
