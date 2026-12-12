// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Replay
{
    /// <summary>The player's scrub bar: buffered range, keyframe ticks, marker pins, playhead.</summary>
    public sealed class ReplayScrubBar : VisualElement
    {
        static readonly Color[] s_Groups =
        {
            new Color(0.95f, 0.75f, 0.2f), new Color(0.35f, 0.8f, 1f), new Color(0.95f, 0.4f, 0.55f), new Color(0.55f, 0.9f, 0.45f),
        };

        IReadOnlyList<double> _keys = Array.Empty<double>();
        IReadOnlyList<ReplayMarker> _markers = Array.Empty<ReplayMarker>();
        double _start, _duration = 1, _time;
        bool _dragging;

        /// <summary>The user dragged to this time.</summary>
        public event Action<double> Scrubbed;
        public bool IsDragging => _dragging;
        public double Value => _time;

        public ReplayScrubBar()
        {
            AddToClassList("rt-scrub");
            generateVisualContent += Draw;
            RegisterCallback<PointerDownEvent>(e =>
            {
                if (e.button != 0) return;
                _dragging = true;
                this.CapturePointer(e.pointerId);
                ScrubTo(e.localPosition.x / Mathf.Max(1f, contentRect.width));
            });
            RegisterCallback<PointerMoveEvent>(e =>
            {
                if (_dragging && this.HasPointerCapture(e.pointerId))
                    ScrubTo(e.localPosition.x / Mathf.Max(1f, contentRect.width));
            });
            RegisterCallback<PointerUpEvent>(e =>
            {
                if (!_dragging) return;
                _dragging = false;
                this.ReleasePointer(e.pointerId);
            });
        }

        /// <summary>Scrubs to a fraction 0..1 of the replay.</summary>
        public void ScrubTo(float fraction)
        {
            double t = _start + Mathf.Clamp01(fraction) * _duration;
            if (Math.Abs(t - _time) < 1e-3) return;
            _time = t;
            MarkDirtyRepaint();
            Scrubbed?.Invoke(t);
        }

        public void Set(double start, double duration, double time, IReadOnlyList<double> keys, IReadOnlyList<ReplayMarker> markers)
        {
            _start = start;
            _duration = Math.Max(1e-3, duration);
            if (!_dragging) _time = time;
            _keys = keys ?? Array.Empty<double>();
            _markers = markers ?? Array.Empty<ReplayMarker>();
            MarkDirtyRepaint();
        }

        public static Color GroupColor(string group) =>
            s_Groups[(int)(AgesCore.NameId(group ?? "") % (uint)s_Groups.Length)];

        float X(double t) => (float)((t - _start) / _duration) * contentRect.width;

        void Draw(MeshGenerationContext ctx)
        {
            float w = contentRect.width, h = contentRect.height;
            if (w < 2) return;
            var p = ctx.painter2D;
            Box(p, 0, h * 0.4f, w, h * 0.2f, new Color(1, 1, 1, 0.18f));
            Box(p, 0, h * 0.4f, Mathf.Clamp(X(_time), 0, w), h * 0.2f, new Color(0.3f, 0.75f, 1f, 0.95f));
            foreach (var k in _keys) Box(p, Mathf.Clamp(X(k), 0, w - 2), h * 0.66f, 2, h * 0.2f, new Color(1, 1, 1, 0.45f));
            foreach (var m in _markers)
            {
                float x = Mathf.Clamp(X(m.Start), 0, w);
                var color = GroupColor(m.Group);
                Box(p, x - 1, h * 0.1f, 2, h * 0.5f, color);
                p.fillColor = color;
                p.BeginPath();
                p.Arc(new Vector2(x, h * 0.14f), h * 0.12f, 0, 360);
                p.Fill();
            }
            p.fillColor = Color.white;
            p.BeginPath();
            p.Arc(new Vector2(Mathf.Clamp(X(_time), 0, w), h * 0.5f), h * 0.22f, 0, 360);
            p.Fill();
        }

        static void Box(Painter2D p, float x, float y, float w, float h, Color c)
        {
            if (w <= 0 || h <= 0) return;
            p.fillColor = c;
            p.BeginPath();
            p.MoveTo(new Vector2(x, y));
            p.LineTo(new Vector2(x + w, y));
            p.LineTo(new Vector2(x + w, y + h));
            p.LineTo(new Vector2(x, y + h));
            p.ClosePath();
            p.Fill();
        }
    }
}
