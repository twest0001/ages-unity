// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// Curve view of the channels of one section: drag keys in time and value, drag the tangent handles
    /// of cubic keys, double-click a curve to add a key, Delete removes the selected key, the mouse wheel
    /// zooms, and the Frame button fits the curves. Every change is undoable.
    /// </summary>
    internal sealed class CineCurveView : VisualElement
    {
        static readonly CustomStyleProperty<Color>[] s_Plot =
        {
            new CustomStyleProperty<Color>("--ages-plot-1"), new CustomStyleProperty<Color>("--ages-plot-2"),
            new CustomStyleProperty<Color>("--ages-plot-3"), new CustomStyleProperty<Color>("--ages-plot-4"),
            new CustomStyleProperty<Color>("--ages-plot-5"), new CustomStyleProperty<Color>("--ages-plot-6"),
        };
        static readonly CustomStyleProperty<Color> s_Accent = new CustomStyleProperty<Color>("--ages-accent");
        static readonly CustomStyleProperty<Color> s_Panel = new CustomStyleProperty<Color>("--ages-panel");
        static readonly CustomStyleProperty<Color> s_Muted = new CustomStyleProperty<Color>("--ages-muted");
        static readonly CustomStyleProperty<Color> s_Playhead = new CustomStyleProperty<Color>("--timeline-playhead");

        const float KeyRadius = 5f;
        const float HitRadius = 8f;

        enum Drag { None, Key, Handle }

        readonly Action _edited;
        readonly VisualElement _surface;
        readonly Label _hint;
        readonly IntegerField _tickField;
        readonly DoubleField _valueField;
        readonly EnumField _interp, _tangent;
        readonly Button _delete;
        readonly VisualElement _keyBar;

        Color[] _plot = { new Color(0.9f, 0.4f, 0.4f), new Color(0.4f, 0.8f, 0.4f), new Color(0.4f, 0.6f, 1f),
                          new Color(0.9f, 0.8f, 0.3f), new Color(0.8f, 0.5f, 0.9f), new Color(0.3f, 0.8f, 0.8f) };
        Color _accent = new Color(0.3f, 0.6f, 1f), _panel = new Color(0, 0, 0, 0.15f), _muted = Color.gray, _head = Color.cyan;

        CinematicSequence _sequence;
        CineSection _section;
        double _tick0, _tick1, _val0 = -1, _val1 = 1;
        int _selChannel = -1, _selKey = -1;
        Drag _drag;
        bool _dragLeave;
        double[][] _arrive = Array.Empty<double[]>(), _leave = Array.Empty<double[]>();
        double _playheadTick = double.NaN;
        bool _suppress;

        public CineCurveView(Action edited)
        {
            _edited = edited;
            style.flexDirection = FlexDirection.Column;
            tooltip = "Curves of the selected section. Drag keys and handles; double-click a curve to add a key.";

            _keyBar = new VisualElement { style = { flexDirection = FlexDirection.Row, alignItems = Align.Center, flexWrap = Wrap.Wrap } };
            _tickField = new IntegerField("Tick") { tooltip = "Time of the selected key in ticks." };
            _tickField.style.minWidth = 120;
            _tickField.RegisterValueChangedCallback(e => { if (!_suppress) EditSelected("Move key", (c, i) => CineCurveEdit.MoveKey(c, i, e.newValue, c.keys[i].value)); });
            _valueField = new DoubleField("Value") { tooltip = "Value of the selected key." };
            _valueField.style.minWidth = 140;
            _valueField.RegisterValueChangedCallback(e => { if (!_suppress) EditSelected("Move key", (c, i) => CineCurveEdit.MoveKey(c, i, c.keys[i].tick, e.newValue)); });
            _interp = new EnumField("Interpolation", CineInterpolation.Cubic) { tooltip = "How the value moves from this key to the next." };
            _interp.style.minWidth = 190;
            _interp.RegisterValueChangedCallback(e => { if (!_suppress) EditSelected("Set key interpolation", (c, i) => CineCurveEdit.SetInterpolation(c, i, (CineInterpolation)e.newValue)); });
            _tangent = new EnumField("Tangent", CineTangent.Auto) { tooltip = "Auto sets the slope from the neighbors. User keeps the handles you drag, Break lets each side differ." };
            _tangent.style.minWidth = 170;
            _tangent.RegisterValueChangedCallback(e => { if (!_suppress) EditSelected("Set key tangent", (c, i) => CineCurveEdit.SetTangentMode(c, i, (CineTangent)e.newValue, _arrive[_selChannel], _leave[_selChannel])); });
            _delete = new Button(DeleteSelected) { text = "Delete key", tooltip = "Remove the selected key (Delete)" };
            var frame = new Button(Frame) { text = "Frame", tooltip = "Fit the view to the curves (F)" };
            _keyBar.Add(_tickField); _keyBar.Add(_valueField); _keyBar.Add(_interp); _keyBar.Add(_tangent);
            _keyBar.Add(_delete); _keyBar.Add(frame);
            Add(_keyBar);

            _surface = new VisualElement { style = { flexGrow = 1, minHeight = 140 }, focusable = true };
            _surface.generateVisualContent += Draw;
            _surface.RegisterCallback<PointerDownEvent>(OnDown);
            _surface.RegisterCallback<PointerMoveEvent>(OnMove);
            _surface.RegisterCallback<PointerUpEvent>(OnUp);
            _surface.RegisterCallback<WheelEvent>(OnWheel);
            _surface.RegisterCallback<KeyDownEvent>(OnKey);
            _surface.RegisterCallback<CustomStyleResolvedEvent>(e =>
            {
                for (int i = 0; i < s_Plot.Length; i++) e.customStyle.TryGetValue(s_Plot[i], out _plot[i]);
                e.customStyle.TryGetValue(s_Accent, out _accent);
                e.customStyle.TryGetValue(s_Panel, out _panel);
                e.customStyle.TryGetValue(s_Muted, out _muted);
                e.customStyle.TryGetValue(s_Playhead, out _head);
                _surface.MarkDirtyRepaint();
            });
            Add(_surface);
            _hint = new Label { style = { opacity = 0.7f } };
            Add(_hint);
            UpdateKeyBar();
        }

        // ---- state ---------------------------------------------------------

        public CineSection Section => _section;
        public int SelectedChannel => _selChannel;
        public int SelectedKey => _selKey;
        internal VisualElement Surface => _surface;

        public void Show(CinematicSequence sequence, CineSection section, string[] channelNames, bool keepView = false)
        {
            bool same = section == _section && sequence == _sequence;
            _sequence = sequence;
            _section = section;
            _names = channelNames ?? Array.Empty<string>();
            if (!same) { _selChannel = _selKey = -1; }
            Recompute();
            if (!same || !keepView) Frame();
            UpdateKeyBar();
            _surface.MarkDirtyRepaint();
        }

        string[] _names = Array.Empty<string>();

        public void SetPlayhead(double tick)
        {
            _playheadTick = tick;
            _surface.MarkDirtyRepaint();
        }

        public void Select(int channel, int key)
        {
            _selChannel = channel;
            _selKey = key;
            UpdateKeyBar();
            _surface.MarkDirtyRepaint();
        }

        void Recompute()
        {
            int n = _section?.channels.Count ?? 0;
            _arrive = new double[n][];
            _leave = new double[n][];
            for (int c = 0; c < n; c++)
            {
                int k = _section.channels[c].keys.Count;
                _arrive[c] = new double[k];
                _leave[c] = new double[k];
                CineCurveMath.Tangents(_section.channels[c].keys, _arrive[c], _leave[c]);
            }
            if (_selChannel >= n || (_selChannel >= 0 && _selKey >= _section.channels[_selChannel].keys.Count)) _selChannel = _selKey = -1;
            _hint.text = n == 0 ? "This section has no value channels to show." : "";
        }

        public void Frame()
        {
            if (_section == null || _section.channels.Count == 0) return;
            CineCurveMath.ValueRange(_section.channels, out _val0, out _val1);
            double t0 = _section.startTick, t1 = _section.endTick;
            foreach (var c in _section.channels)
                foreach (var k in c.keys) { t0 = Math.Min(t0, k.tick); t1 = Math.Max(t1, k.tick); }
            double pad = Math.Max(1, (t1 - t0) * 0.05);
            _tick0 = t0 - pad; _tick1 = t1 + pad;
            _surface.MarkDirtyRepaint();
        }

        // ---- coordinates ---------------------------------------------------

        Rect Area => _surface.contentRect;
        float X(double tick) => (float)((tick - _tick0) / Math.Max(1e-9, _tick1 - _tick0) * Area.width);
        float Y(double value) => (float)((1 - (value - _val0) / Math.Max(1e-12, _val1 - _val0)) * Area.height);
        double TickAt(float x) => _tick0 + x / Math.Max(1f, Area.width) * (_tick1 - _tick0);
        double ValueAt(float y) => _val0 + (1 - y / Math.Max(1f, Area.height)) * (_val1 - _val0);

        Vector2 HandlePos(int c, int i, bool leave)
        {
            var keys = _section.channels[c].keys;
            double h = CineCurveEdit.HandleTicks(keys, i, leave, Math.Max(1, _section.endTick - _section.startTick));
            double dt = leave ? h : -h;
            double slope = leave ? _leave[c][i] : _arrive[c][i];
            return new Vector2(X(keys[i].tick + dt), Y(keys[i].value + slope * dt));
        }

        bool HasHandles(int c, int i) => _section.channels[c].keys[i].interpolation == CineInterpolation.Cubic;

        // ---- drawing -------------------------------------------------------

        void Draw(MeshGenerationContext ctx)
        {
            var r = Area;
            if (r.width < 4 || r.height < 4) return;
            var p = ctx.painter2D;
            p.fillColor = _panel;
            p.BeginPath(); p.MoveTo(Vector2.zero); p.LineTo(new Vector2(r.width, 0)); p.LineTo(new Vector2(r.width, r.height)); p.LineTo(new Vector2(0, r.height)); p.ClosePath();
            p.Fill();

            // grid at the zero value and the section range
            p.lineWidth = 1;
            p.strokeColor = new Color(_muted.r, _muted.g, _muted.b, 0.5f);
            if (_val0 < 0 && _val1 > 0) Line(p, 0, Y(0), r.width, Y(0));
            if (_section == null) return;
            Line(p, X(_section.startTick), 0, X(_section.startTick), r.height);
            Line(p, X(_section.endTick), 0, X(_section.endTick), r.height);
            if (!double.IsNaN(_playheadTick))
            {
                p.strokeColor = _head;
                Line(p, X(_playheadTick), 0, X(_playheadTick), r.height);
            }

            for (int c = 0; c < _section.channels.Count; c++)
            {
                var ch = _section.channels[c];
                var color = _plot[c % _plot.Length];
                bool selectedChannel = c == _selChannel;
                p.strokeColor = new Color(color.r, color.g, color.b, selectedChannel || _selChannel < 0 ? 1f : 0.55f);
                p.lineWidth = selectedChannel ? 2.5f : 1.5f;
                p.BeginPath();
                int steps = Mathf.Clamp((int)(r.width / 3f), 8, 400);
                for (int s = 0; s <= steps; s++)
                {
                    float x = r.width * s / steps;
                    var pt = new Vector2(x, Mathf.Clamp(Y(CineCurveMath.Evaluate(ch, TickAt(x), _arrive[c], _leave[c])), -50, r.height + 50));
                    if (s == 0) p.MoveTo(pt); else p.LineTo(pt);
                }
                p.Stroke();

                for (int i = 0; i < ch.keys.Count; i++)
                {
                    var pos = new Vector2(X(ch.keys[i].tick), Y(ch.keys[i].value));
                    bool sel = c == _selChannel && i == _selKey;
                    if (sel && HasHandles(c, i))
                    {
                        p.strokeColor = new Color(color.r, color.g, color.b, 0.8f);
                        p.lineWidth = 1;
                        foreach (bool leave in new[] { false, true })
                        {
                            if (leave ? i >= ch.keys.Count - 1 : i == 0) continue;
                            var h = HandlePos(c, i, leave);
                            Line(p, pos.x, pos.y, h.x, h.y);
                            p.fillColor = color;
                            Dot(p, h, 3.5f);
                        }
                    }
                    p.fillColor = sel ? Color.white : color;
                    Dot(p, pos, sel ? KeyRadius + 1.5f : KeyRadius);
                }
            }
        }

        static void Line(Painter2D p, float x0, float y0, float x1, float y1)
        {
            p.BeginPath(); p.MoveTo(new Vector2(x0, y0)); p.LineTo(new Vector2(x1, y1)); p.Stroke();
        }

        static void Dot(Painter2D p, Vector2 c, float r)
        {
            p.BeginPath(); p.Arc(c, r, 0, 360); p.ClosePath(); p.Fill();
        }

        // ---- pointer -------------------------------------------------------

        bool FindKey(Vector2 pos, out int channel, out int key)
        {
            channel = key = -1;
            float best = HitRadius * HitRadius;
            for (int c = 0; _section != null && c < _section.channels.Count; c++)
                for (int i = 0; i < _section.channels[c].keys.Count; i++)
                {
                    var k = _section.channels[c].keys[i];
                    float d = (new Vector2(X(k.tick), Y(k.value)) - pos).sqrMagnitude;
                    if (d <= best) { best = d; channel = c; key = i; }
                }
            return channel >= 0;
        }

        bool FindHandle(Vector2 pos, out bool leave)
        {
            leave = false;
            if (_section == null || _selChannel < 0 || _selKey < 0 || !HasHandles(_selChannel, _selKey)) return false;
            int count = _section.channels[_selChannel].keys.Count;
            foreach (bool l in new[] { true, false })
            {
                if (l ? _selKey >= count - 1 : _selKey == 0) continue;
                if ((HandlePos(_selChannel, _selKey, l) - pos).sqrMagnitude <= HitRadius * HitRadius) { leave = l; return true; }
            }
            return false;
        }

        void OnDown(PointerDownEvent e)
        {
            if (e.button != 0 || _section == null || _sequence == null) return;
            _surface.Focus();
            var pos = e.localPosition;
            if (FindHandle(pos, out bool leave))
            {
                Undo.RecordObject(_sequence, "Edit cinematic tangent");
                _drag = Drag.Handle; _dragLeave = leave;
                _surface.CapturePointer(e.pointerId);
                e.StopPropagation();
                return;
            }
            if (FindKey(pos, out int c, out int i))
            {
                Undo.RecordObject(_sequence, "Edit cinematic key");
                Select(c, i);
                _drag = Drag.Key;
                _surface.CapturePointer(e.pointerId);
                e.StopPropagation();
                return;
            }
            if (e.clickCount >= 2 && NearestCurve(pos, out int ch))
            {
                Undo.RecordObject(_sequence, "Add cinematic key");
                int tick = SnapTick(TickAt(pos.x));
                CineCurveEdit.AddKey(_section.channels[ch], tick, CineCurveMath.Evaluate(_section.channels[ch], tick));
                Changed();
                int idx = _section.channels[ch].keys.FindIndex(k => k.tick == tick);
                Select(ch, idx);
                e.StopPropagation();
                return;
            }
            Select(-1, -1);
        }

        bool NearestCurve(Vector2 pos, out int channel)
        {
            channel = -1;
            float best = HitRadius * 2;
            for (int c = 0; c < _section.channels.Count; c++)
            {
                float y = Y(CineCurveMath.Evaluate(_section.channels[c], TickAt(pos.x), _arrive[c], _leave[c]));
                if (Mathf.Abs(y - pos.y) < best) { best = Mathf.Abs(y - pos.y); channel = c; }
            }
            return channel >= 0;
        }

        int SnapTick(double tick)
        {
            var s = _sequence;
            if (s.displayRate.x > 0 && s.displayRate.y > 0 && s.tickRate.y > 0)
            {
                double f = (double)s.tickRate.x * s.displayRate.y / ((double)s.tickRate.y * s.displayRate.x);
                if (f >= 1) tick = Math.Round(tick / f) * f;
            }
            return (int)Math.Round(tick);
        }

        void OnMove(PointerMoveEvent e)
        {
            if (_drag == Drag.None || !_surface.HasPointerCapture(e.pointerId) || _selChannel < 0) return;
            var ch = _section.channels[_selChannel];
            var pos = e.localPosition;
            if (_drag == Drag.Key)
            {
                CineCurveEdit.MoveKey(ch, _selKey, SnapTick(TickAt(pos.x)), ValueAt(pos.y));
            }
            else
            {
                CineCurveEdit.DragHandle(ch, _selKey, _dragLeave, TickAt(pos.x), ValueAt(pos.y), _arrive[_selChannel], _leave[_selChannel]);
            }
            Changed();
        }

        void OnUp(PointerUpEvent e)
        {
            if (_drag == Drag.None) return;
            _drag = Drag.None;
            _surface.ReleasePointer(e.pointerId);
            UpdateKeyBar();
        }

        void OnWheel(WheelEvent e)
        {
            var pos = e.localMousePosition;
            double factor = e.delta.y > 0 ? 1.15 : 1 / 1.15;
            double t = TickAt(pos.x), v = ValueAt(pos.y);
            if (!e.shiftKey) { _tick0 = t - (t - _tick0) * factor; _tick1 = t + (_tick1 - t) * factor; }
            if (!e.ctrlKey && !e.commandKey) { _val0 = v - (v - _val0) * factor; _val1 = v + (_val1 - v) * factor; }
            _surface.MarkDirtyRepaint();
            e.StopPropagation();
        }

        void OnKey(KeyDownEvent e)
        {
            if (e.keyCode == KeyCode.Delete || e.keyCode == KeyCode.Backspace) { DeleteSelected(); e.StopPropagation(); }
            else if (e.keyCode == KeyCode.F) { Frame(); e.StopPropagation(); }
        }

        // ---- editing -------------------------------------------------------

        void Changed()
        {
            Recompute();
            UpdateKeyBar();
            _surface.MarkDirtyRepaint();
            _edited?.Invoke();
        }

        void EditSelected(string undoName, Action<CineChannel, int> edit)
        {
            if (_sequence == null || _selChannel < 0 || _selKey < 0) return;
            Undo.RecordObject(_sequence, undoName);
            edit(_section.channels[_selChannel], _selKey);
            Changed();
        }

        public void DeleteSelected()
        {
            if (_sequence == null || _selChannel < 0 || _selKey < 0) return;
            Undo.RecordObject(_sequence, "Delete cinematic key");
            _section.channels[_selChannel].keys.RemoveAt(_selKey);
            _selKey = -1;
            Changed();
        }

        void UpdateKeyBar()
        {
            bool has = _section != null && _selChannel >= 0 && _selKey >= 0 && _selChannel < _section.channels.Count
                       && _selKey < _section.channels[_selChannel].keys.Count;
            _keyBar.style.display = _section == null || _section.channels.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _tickField.SetEnabled(has); _valueField.SetEnabled(has); _interp.SetEnabled(has);
            _tangent.SetEnabled(has && _section.channels[_selChannel].keys[_selKey].interpolation == CineInterpolation.Cubic);
            _delete.SetEnabled(has);
            if (!has)
            {
                if (_section != null && _section.channels.Count > 0 && _drag == Drag.None)
                    _hint.text = "Select a key to edit it. Double-click a curve to add a key.";
                return;
            }
            var k = _section.channels[_selChannel].keys[_selKey];
            _suppress = true;
            _tickField.SetValueWithoutNotify(k.tick);
            _valueField.SetValueWithoutNotify(k.value);
            _interp.SetValueWithoutNotify(k.interpolation);
            _tangent.SetValueWithoutNotify(k.tangent);
            _suppress = false;
            string name = _selChannel < _names.Length ? _names[_selChannel] : "Channel " + (_selChannel + 1);
            _hint.text = $"{name}, key {_selKey + 1} of {_section.channels[_selChannel].keys.Count}";
        }

        /// <summary>Names of the channels of a track type, for the legend and the key bar.</summary>
        public static string[] ChannelNames(CineTrackType type) => type switch
        {
            CineTrackType.Transform => new[] { "Position X", "Position Y", "Position Z", "Rotation X", "Rotation Y", "Rotation Z", "Scale X", "Scale Y", "Scale Z" },
            CineTrackType.Color => new[] { "R", "G", "B", "A" },
            CineTrackType.Vector => new[] { "X", "Y", "Z" },
            _ => new[] { "Value" },
        };
    }
}
