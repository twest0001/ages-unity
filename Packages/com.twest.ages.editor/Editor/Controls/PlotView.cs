// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Line plot with several series and a legend: rolling (Push) for live values such as
    /// frame timings or attributes, or fixed (SetValues) for loss curves and decays.
    /// </summary>
    public sealed class PlotView : VisualElement
    {
        sealed class Series
        {
            public string Name;
            public float[] Data;
            public int Count, Head;
            public VisualElement Swatch;
            public Label Value;
        }

        static readonly CustomStyleProperty<Color> s_Grid = new CustomStyleProperty<Color>("--plot-grid");
        static readonly CustomStyleProperty<Color>[] s_Colors =
        {
            new CustomStyleProperty<Color>("--plot-1"), new CustomStyleProperty<Color>("--plot-2"),
            new CustomStyleProperty<Color>("--plot-3"), new CustomStyleProperty<Color>("--plot-4"),
            new CustomStyleProperty<Color>("--plot-5"), new CustomStyleProperty<Color>("--plot-6"),
        };

        readonly List<Series> _series = new List<Series>();
        readonly VisualElement _area = new VisualElement();
        readonly VisualElement _legend = new VisualElement();
        readonly Label _top = new Label(), _bottom = new Label();
        readonly Color[] _colors = { Color.cyan, Color.yellow, Color.green, Color.white, Color.magenta, Color.red };
        Color _grid = Color.gray;
        float _lo, _hi = 1;

        /// <summary>Fixed axis limits; null = fit the data.</summary>
        public float? MinY, MaxY;
        /// <summary>Unit suffix on the axis labels and legend values.</summary>
        public string Unit = "";
        /// <summary>Log10 Y axis (loss curves).</summary>
        public bool LogY;

        public PlotView()
        {
            style.flexGrow = 1;
            _area.AddToClassList("ages-plot");
            _area.generateVisualContent += Draw;
            _area.RegisterCallback<CustomStyleResolvedEvent>(OnStyles);
            foreach (var l in new[] { _top, _bottom })
            {
                l.AddToClassList("ages-plot__axis");
                l.pickingMode = PickingMode.Ignore;
                _area.Add(l);
            }
            _top.style.top = 1;
            _bottom.style.bottom = 1;
            Add(_area);
            _legend.AddToClassList("ages-plot__legend");
            Add(_legend);
        }

        /// <summary>Adds a series; returns its index. Capacity = samples kept.</summary>
        public int AddSeries(string name, int capacity = 300)
        {
            var s = new Series { Name = name, Data = new float[Mathf.Max(2, capacity)] };
            var item = new VisualElement();
            item.AddToClassList("ages-plot__legend-item");
            s.Swatch = new VisualElement();
            s.Swatch.AddToClassList("ages-plot__swatch");
            item.Add(s.Swatch);
            item.Add(new Label(name));
            s.Value = new Label();
            s.Value.AddToClassList("ages-muted");
            s.Value.style.marginLeft = 4;
            item.Add(s.Value);
            _legend.Add(item);
            _series.Add(s);
            UpdateSwatches();
            return _series.Count - 1;
        }

        /// <summary>Appends a sample to a rolling series.</summary>
        public void Push(int series, float value)
        {
            var s = _series[series];
            s.Data[s.Head] = value;
            s.Head = (s.Head + 1) % s.Data.Length;
            if (s.Count < s.Data.Length) s.Count++;
            s.Value.text = Format(value);
            Recompute();
        }

        /// <summary>Replaces a series with fixed values (oldest first).</summary>
        public void SetValues(int series, IReadOnlyList<float> values)
        {
            var s = _series[series];
            if (s.Data.Length < values.Count) s.Data = new float[values.Count];
            for (int i = 0; i < values.Count; i++) s.Data[i] = values[i];
            s.Count = values.Count;
            s.Head = values.Count % s.Data.Length;
            if (values.Count > 0) s.Value.text = Format(values[values.Count - 1]);
            Recompute();
        }

        public void ClearData()
        {
            foreach (var s in _series) { s.Count = 0; s.Head = 0; s.Value.text = ""; }
            Recompute();
        }

        string Format(float v) => (Mathf.Abs(v) >= 100 ? v.ToString("F0") : Mathf.Abs(v) >= 1 ? v.ToString("F2") : v.ToString("G3")) + Unit;

        float Sample(Series s, int i) => s.Data[(s.Head - s.Count + i + s.Data.Length) % s.Data.Length];

        float Y(float v) => LogY ? Mathf.Log10(Mathf.Max(1e-12f, v)) : v;

        void OnStyles(CustomStyleResolvedEvent e)
        {
            e.customStyle.TryGetValue(s_Grid, out _grid);
            for (int i = 0; i < s_Colors.Length; i++) e.customStyle.TryGetValue(s_Colors[i], out _colors[i]);
            UpdateSwatches();
            _area.MarkDirtyRepaint();
        }

        void UpdateSwatches()
        {
            for (int i = 0; i < _series.Count; i++) _series[i].Swatch.style.backgroundColor = _colors[i % _colors.Length];
        }

        /// <summary>Axis range and labels; never inside Draw (labels can't change during rendering).</summary>
        void Recompute()
        {
            float lo = float.MaxValue, hi = float.MinValue;
            foreach (var s in _series)
                for (int i = 0; i < s.Count; i++)
                {
                    float v = Y(Sample(s, i));
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
            if (MinY.HasValue) lo = Y(MinY.Value);
            if (MaxY.HasValue) hi = Y(MaxY.Value);
            if (lo > hi) { lo = 0; hi = 1; }
            if (hi - lo < 1e-6f) { hi += 0.5f; lo -= 0.5f; }
            _lo = lo;
            _hi = hi;
            _top.text = Format(LogY ? Mathf.Pow(10, hi) : hi);
            _bottom.text = Format(LogY ? Mathf.Pow(10, lo) : lo);
            _area.MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext ctx)
        {
            var r = _area.contentRect;
            if (r.width < 4 || r.height < 4) return;
            float lo = _lo, hi = _hi;
            var p = ctx.painter2D;
            p.strokeColor = _grid;
            p.lineWidth = 1;
            p.BeginPath();
            for (int g = 1; g < 4; g++)
            {
                float y = r.height * g / 4f;
                p.MoveTo(new Vector2(0, y));
                p.LineTo(new Vector2(r.width, y));
            }
            p.Stroke();

            for (int si = 0; si < _series.Count; si++)
            {
                var s = _series[si];
                if (s.Count < 2) continue;
                p.strokeColor = _colors[si % _colors.Length];
                p.lineWidth = 1.5f;
                p.lineJoin = LineJoin.Round;
                p.BeginPath();
                float span = Mathf.Max(1, s.Count - 1);
                for (int i = 0; i < s.Count; i++)
                {
                    float x = r.width * i / span;
                    float y = r.height - (Y(Sample(s, i)) - lo) / (hi - lo) * r.height;
                    if (i == 0) p.MoveTo(new Vector2(x, y));
                    else p.LineTo(new Vector2(x, y));
                }
                p.Stroke();
            }
        }
    }
}
