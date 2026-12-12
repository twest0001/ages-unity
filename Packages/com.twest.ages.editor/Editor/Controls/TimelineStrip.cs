// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Time ruler with a playhead, keyframe ticks, marker pins and ranges. Drag to scrub
    /// (TimeChanged fires while dragging). Used for replays, clips, warp windows, effect
    /// durations and debugger history.
    /// </summary>
    public sealed class TimelineStrip : VisualElement
    {
        public struct Marker
        {
            public double Time;
            public string Label;
            /// <summary>0..2: marker colour slot (--timeline-marker-1..3).</summary>
            public int Color;
        }

        public struct Range
        {
            public double Start, End;
            public string Label;
        }

        static readonly CustomStyleProperty<Color> s_Tick = new CustomStyleProperty<Color>("--timeline-tick");
        static readonly CustomStyleProperty<Color> s_Playhead = new CustomStyleProperty<Color>("--timeline-playhead");
        static readonly CustomStyleProperty<Color> s_Key = new CustomStyleProperty<Color>("--timeline-key");
        static readonly CustomStyleProperty<Color> s_Range = new CustomStyleProperty<Color>("--timeline-range");
        static readonly CustomStyleProperty<Color>[] s_Markers =
        {
            new CustomStyleProperty<Color>("--timeline-marker-1"),
            new CustomStyleProperty<Color>("--timeline-marker-2"),
            new CustomStyleProperty<Color>("--timeline-marker-3"),
        };

        Color _tick = Color.gray, _playhead = Color.cyan, _key = Color.gray, _range = Color.green;
        readonly Color[] _marker = { Color.yellow, Color.cyan, Color.magenta };

        readonly List<Marker> _markers = new List<Marker>();
        readonly List<double> _keys = new List<double>();
        readonly List<Range> _ranges = new List<Range>();
        readonly List<Label> _labels = new List<Label>();
        double _start, _end = 10, _time;
        bool _dragging;

        public event Action<double> TimeChanged;
        public bool Interactive = true;
        /// <summary>Appended to the ruler labels.</summary>
        public string Unit = "s";

        public double Start => _start;
        public double End => _end;

        public double Time
        {
            get => _time;
            set
            {
                _time = Math.Max(_start, Math.Min(_end, value));
                MarkDirtyRepaint();
            }
        }

        public TimelineStrip()
        {
            AddToClassList("ages-timeline");
            generateVisualContent += Draw;
            RegisterCallback<CustomStyleResolvedEvent>(OnStyles);
            RegisterCallback<GeometryChangedEvent>(_ => LayoutLabels());
            RegisterCallback<PointerDownEvent>(OnDown);
            RegisterCallback<PointerMoveEvent>(OnMove);
            RegisterCallback<PointerUpEvent>(OnUp);
        }

        public void SetRange(double start, double end)
        {
            _start = start;
            _end = Math.Max(start + 1e-6, end);
            _time = Math.Max(_start, Math.Min(_end, _time));
            LayoutLabels();
            MarkDirtyRepaint();
        }

        public void SetMarkers(IEnumerable<Marker> markers) { _markers.Clear(); _markers.AddRange(markers); LayoutLabels(); MarkDirtyRepaint(); }
        public void SetKeys(IEnumerable<double> keys) { _keys.Clear(); _keys.AddRange(keys); MarkDirtyRepaint(); }
        public void SetRanges(IEnumerable<Range> ranges) { _ranges.Clear(); _ranges.AddRange(ranges); LayoutLabels(); MarkDirtyRepaint(); }

        void OnStyles(CustomStyleResolvedEvent e)
        {
            e.customStyle.TryGetValue(s_Tick, out _tick);
            e.customStyle.TryGetValue(s_Playhead, out _playhead);
            e.customStyle.TryGetValue(s_Key, out _key);
            e.customStyle.TryGetValue(s_Range, out _range);
            for (int i = 0; i < 3; i++) e.customStyle.TryGetValue(s_Markers[i], out _marker[i]);
            MarkDirtyRepaint();
        }

        float X(double t) => (float)((t - _start) / (_end - _start) * contentRect.width);
        double T(float x) => _start + x / Math.Max(1f, contentRect.width) * (_end - _start);

        public static double NiceStep(double raw)
        {
            if (raw <= 0) return 1;
            double p = Math.Pow(10, Math.Floor(Math.Log10(raw)));
            foreach (double m in new[] { 1.0, 2.0, 5.0, 10.0 })
                if (m * p >= raw) return m * p;
            return 10 * p;
        }

        public static string FormatTime(double t, double step, string unit = "s")
        {
            if (Math.Abs(t) >= 60) return $"{(int)(t / 60)}:{Math.Abs(t % 60):00}";
            return step < 1 ? t.ToString("0.0#") + unit : t.ToString("0") + unit;
        }

        double TickStep() => NiceStep((_end - _start) / Math.Max(1, contentRect.width / 70f));

        void Draw(MeshGenerationContext ctx)
        {
            var r = contentRect;
            if (r.width < 2) return;
            var p = ctx.painter2D;
            float h = r.height;

            foreach (var range in _ranges)
            {
                float x0 = Mathf.Max(0, X(range.Start)), x1 = Mathf.Min(r.width, X(range.End));
                if (x1 <= x0) continue;
                p.fillColor = new Color(_range.r, _range.g, _range.b, 0.45f);
                Rect(p, x0, h * 0.55f, x1 - x0, h * 0.3f);
                p.Fill();
            }

            double step = TickStep();
            p.strokeColor = _tick;
            p.lineWidth = 1;
            p.BeginPath();
            for (double t = Math.Ceiling(_start / step) * step; t <= _end + 1e-9; t += step)
            {
                float x = X(t);
                p.MoveTo(new Vector2(x, 0));
                p.LineTo(new Vector2(x, h * 0.35f));
                float xm = X(t + step / 2);
                if (xm < r.width)
                {
                    p.MoveTo(new Vector2(xm, h * 0.2f));
                    p.LineTo(new Vector2(xm, h * 0.35f));
                }
            }
            p.Stroke();

            p.strokeColor = _key;
            p.BeginPath();
            foreach (double k in _keys)
            {
                float x = X(k);
                if (x < 0 || x > r.width) continue;
                p.MoveTo(new Vector2(x, h * 0.88f));
                p.LineTo(new Vector2(x, h));
            }
            p.Stroke();

            foreach (var m in _markers)
            {
                float x = X(m.Time);
                if (x < 0 || x > r.width) continue;
                var c = _marker[Mathf.Clamp(m.Color, 0, 2)];
                p.strokeColor = c;
                p.lineWidth = 1.5f;
                p.BeginPath();
                p.MoveTo(new Vector2(x, h * 0.4f));
                p.LineTo(new Vector2(x, h));
                p.Stroke();
                p.fillColor = c;
                p.BeginPath();
                p.MoveTo(new Vector2(x - 4, h * 0.4f));
                p.LineTo(new Vector2(x + 4, h * 0.4f));
                p.LineTo(new Vector2(x, h * 0.4f + 6));
                p.ClosePath();
                p.Fill();
            }

            float px = X(_time);
            p.strokeColor = _playhead;
            p.lineWidth = 2;
            p.BeginPath();
            p.MoveTo(new Vector2(px, 0));
            p.LineTo(new Vector2(px, h));
            p.Stroke();
            p.fillColor = _playhead;
            p.BeginPath();
            p.MoveTo(new Vector2(px - 5, 0));
            p.LineTo(new Vector2(px + 5, 0));
            p.LineTo(new Vector2(px, 6));
            p.ClosePath();
            p.Fill();
        }

        static void Rect(Painter2D p, float x, float y, float w, float h)
        {
            p.BeginPath();
            p.MoveTo(new Vector2(x, y));
            p.LineTo(new Vector2(x + w, y));
            p.LineTo(new Vector2(x + w, y + h));
            p.LineTo(new Vector2(x, y + h));
            p.ClosePath();
        }

        void LayoutLabels()
        {
            var r = contentRect;
            if (float.IsNaN(r.width) || r.width < 2) return;
            int used = 0;
            double step = TickStep();
            for (double t = Math.Ceiling(_start / step) * step; t <= _end + 1e-9; t += step)
                Place(ref used, FormatTime(t, step, Unit), X(t) + 2, 0);
            foreach (var m in _markers)
                if (!string.IsNullOrEmpty(m.Label)) Place(ref used, m.Label, X(m.Time) + 5, r.height * 0.30f);
            foreach (var range in _ranges)
                if (!string.IsNullOrEmpty(range.Label)) Place(ref used, range.Label, Mathf.Max(0, X(range.Start)) + 2, r.height * 0.58f);
            for (int i = used; i < _labels.Count; i++) _labels[i].style.display = DisplayStyle.None;
        }

        void Place(ref int used, string text, float x, float y)
        {
            if (used == _labels.Count)
            {
                var l = new Label { pickingMode = PickingMode.Ignore };
                l.AddToClassList("ages-timeline__label");
                _labels.Add(l);
                Add(l);
            }
            var label = _labels[used++];
            label.text = text;
            label.style.left = x;
            label.style.top = y;
            label.style.display = DisplayStyle.Flex;
        }

        void OnDown(PointerDownEvent e)
        {
            if (!Interactive || e.button != 0) return;
            _dragging = true;
            this.CapturePointer(e.pointerId);
            Scrub(e.localPosition.x);
            e.StopPropagation();
        }

        void OnMove(PointerMoveEvent e)
        {
            if (_dragging && this.HasPointerCapture(e.pointerId)) Scrub(e.localPosition.x);
        }

        void OnUp(PointerUpEvent e)
        {
            if (!_dragging) return;
            _dragging = false;
            this.ReleasePointer(e.pointerId);
        }

        void Scrub(float x)
        {
            Time = T(x - contentRect.x);
            TimeChanged?.Invoke(_time);
        }
    }
}
