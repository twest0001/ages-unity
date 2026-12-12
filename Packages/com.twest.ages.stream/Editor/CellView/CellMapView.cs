// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>Top-down map of cells and sources. Drag pans, wheel zooms, F frames, click picks a cell.</summary>
    internal sealed class CellMapView : VisualElement
    {
        public new StreamingLayout layout;
        public Func<int, Color> colorOf;
        public IReadOnlyList<AgesStreamSource> sources;
        public IReadOnlyList<AgesStreamShape> shapes;
        public Action<int> picked;

        Vector2 _centre;
        float _scale; // pixels per host unit; 0 = frame on next draw
        Vector2 _dragFrom;
        bool _dragged;

        public CellMapView()
        {
            style.flexGrow = 1;
            style.overflow = Overflow.Hidden;
            focusable = true;
            generateVisualContent += Draw;
            RegisterCallback<WheelEvent>(e =>
            {
                float k = e.delta.y > 0 ? 0.85f : 1f / 0.85f;
                var before = ToWorld(e.localMousePosition);
                _scale = Mathf.Clamp(_scale * k, 0.001f, 100f);
                _centre += before - ToWorld(e.localMousePosition);
                MarkDirtyRepaint();
                e.StopPropagation();
            });
            RegisterCallback<PointerDownEvent>(e => { _dragFrom = e.localPosition; _dragged = false; this.CapturePointer(e.pointerId); Focus(); });
            RegisterCallback<PointerMoveEvent>(e =>
            {
                if (!this.HasPointerCapture(e.pointerId)) return;
                Vector2 delta = (Vector2)e.localPosition - _dragFrom;
                if (!_dragged && delta.sqrMagnitude < 9) return;
                _dragged = true;
                _centre -= new Vector2(delta.x, -delta.y) / _scale;
                _dragFrom = e.localPosition;
                MarkDirtyRepaint();
            });
            RegisterCallback<PointerUpEvent>(e =>
            {
                this.ReleasePointer(e.pointerId);
                if (!_dragged) Pick(ToWorld(e.localPosition));
            });
            RegisterCallback<KeyDownEvent>(e => { if (e.keyCode == KeyCode.F && !e.actionKey) { _scale = 0; MarkDirtyRepaint(); } });
        }

        Vector2 ToWorld(Vector2 p)
        {
            var half = contentRect.size * 0.5f;
            return _centre + new Vector2(p.x - half.x, half.y - p.y) / Mathf.Max(_scale, 1e-6f);
        }

        Vector2 ToView(float x, float z)
        {
            var half = contentRect.size * 0.5f;
            return new Vector2(half.x + (x - _centre.x) * _scale, half.y - (z - _centre.y) * _scale);
        }

        void Pick(Vector2 world)
        {
            if (layout == null) return;
            int best = -1;
            float area = float.PositiveInfinity;
            for (int i = 0; i < layout.cells.Count; i++)
            {
                var c = layout.cells[i];
                if (!CellViewState.Shows(layout, c)) continue;
                var b = c.bounds;
                if (world.x < b.min.x || world.x > b.max.x || world.y < b.min.z || world.y > b.max.z) continue;
                if (b.size.x * b.size.z < area) { area = b.size.x * b.size.z; best = i; }
            }
            if (best >= 0) picked?.Invoke(best);
        }

        void Draw(MeshGenerationContext context)
        {
            if (layout == null || contentRect.width < 2) return;
            var p = context.painter2D;
            if (_scale <= 0) Frame();
            for (int i = 0; i < layout.cells.Count; i++)
            {
                var c = layout.cells[i];
                if (!CellViewState.Shows(layout, c)) continue;
                var a = ToView(c.bounds.min.x, c.bounds.max.z);
                var b = ToView(c.bounds.max.x, c.bounds.min.z);
                if (b.x < 0 || b.y < 0 || a.x > contentRect.width || a.y > contentRect.height) continue;
                var color = colorOf != null ? colorOf(i) : CellColors.LayerSet(c.layers);
                bool selected = CellViewState.Selected.Contains(i);
                p.fillColor = new Color(color.r, color.g, color.b, selected ? 0.8f : 0.35f);
                p.strokeColor = selected ? Color.white : color;
                p.lineWidth = selected ? 2 : 1;
                p.BeginPath();
                p.MoveTo(a);
                p.LineTo(new Vector2(b.x, a.y));
                p.LineTo(b);
                p.LineTo(new Vector2(a.x, b.y));
                p.ClosePath();
                p.Fill();
                p.Stroke();
            }
            if (sources == null) return;
            foreach (var s in sources)
            {
                var at = ToView(s.position.x, s.position.z);
                var q = new Quaternion(s.rotation.x, s.rotation.y, s.rotation.z, s.rotation.w);
                var forward = q * Vector3.forward;
                p.strokeColor = s.target_state == AgesStreamH.AGES_STREAM_ACTIVATED ? CellColors.Ok : CellColors.Busy;
                p.lineWidth = 1.5f;
                for (int g = 0; g < layout.grids.Count; g++)
                {
                    if (CellViewState.Grid >= 0 ? g != CellViewState.Grid : layout.grids[g].isProxyGrid) continue;
                    if (s.shape_count == 0) Circle(p, at, layout.grids[g].loadingRange);
                    else
                        for (uint k = 0; shapes != null && k < s.shape_count && s.shape_first + k < shapes.Count; k++)
                        {
                            var shape = shapes[(int)(s.shape_first + k)];
                            bool gridRange = (shape.flags & AgesStreamH.AGES_STREAM_SHAPE_GRID_RANGE) != 0;
                            Circle(p, at, (gridRange ? layout.grids[g].loadingRange * shape.range_scale : shape.radius) + s.extra_radius);
                        }
                }
                p.fillColor = p.strokeColor;
                p.BeginPath();
                p.Arc(at, 4, 0, 360);
                p.Fill();
                p.BeginPath();
                p.MoveTo(at);
                p.LineTo(at + new Vector2(forward.x, -forward.z).normalized * 16);
                p.Stroke();
            }
        }

        void Circle(Painter2D p, Vector2 at, float radius)
        {
            p.BeginPath();
            p.Arc(at, Mathf.Max(1, radius * _scale), 0, 360);
            p.Stroke();
        }

        void Frame()
        {
            var bounds = new Bounds();
            bool any = false;
            foreach (var c in layout.cells)
            {
                if (!CellViewState.Shows(layout, c)) continue;
                if (!any) { bounds = c.bounds; any = true; }
                else bounds.Encapsulate(c.bounds);
            }
            if (!any) { _scale = 1; return; }
            _centre = new Vector2(bounds.center.x, bounds.center.z);
            _scale = 0.95f * Mathf.Min(contentRect.width / Mathf.Max(1, bounds.size.x), contentRect.height / Mathf.Max(1, bounds.size.z));
        }
    }
}
