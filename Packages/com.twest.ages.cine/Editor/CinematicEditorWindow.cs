// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// Timeline editor for a <see cref="CinematicSequence"/>: a track list, a time ruler, one lane per
    /// track with draggable sections and key ticks, and the selected section's fields underneath.
    /// Everything is undoable. In Play mode, dragging the ruler scrubs a player that uses the sequence.
    /// </summary>
    [AgesCapture(1000, 520)]
    internal sealed class CinematicEditorWindow : AgesWindow
    {
        protected override string SystemName => CineSystem.Name;
        protected override string SystemPackage => CineSystem.Package;
        protected override int RefreshMs => 500;

        const float LaneHeight = 26f;
        const float NameWidth = 210f;

        [SerializeField] CinematicSequence _sequence;
        SerializedObject _so;
        ObjectField _sequenceField;
        TimelineStrip _ruler;
        VisualElement _names, _lanes, _props, _split, _dropHint;
        CineCurveView _curves;
        Toggle _curvesToggle, _previewToggle;
        string _filter = "";
        int _selTrack = -1, _selSection = -1;
        double _playhead;
        int _rebuiltRevision = -1;

        [MenuItem("Window/AGES/Cinematics/Cinematic Editor")]
        [AgesTool(CineSystem.Package, "Cinematic Editor", Description = "Edit tracks and sections on a timeline", Order = 0)]
        public static CinematicEditorWindow Open()
        {
            var w = GetWindow<CinematicEditorWindow>();
            w.titleContent = new GUIContent("Cinematic Editor");
            return w;
        }

        /// <summary>Open the editor on a sequence (double-clicking the asset does this).</summary>
        public static void Open(CinematicSequence sequence)
        {
            var w = Open();
            w.SetSequence(sequence);
        }

        void OnEnable()
        {
            Selection.selectionChanged += OnSelection;
            Undo.undoRedoPerformed += OnUndo;
            CineEditorContext.Changed += OnContext;
        }

        void OnDisable()
        {
            Selection.selectionChanged -= OnSelection;
            Undo.undoRedoPerformed -= OnUndo;
            CineEditorContext.Changed -= OnContext;
            CineEditorContext.StopPreview(this);
        }

        // The Scene view overlay moves the same playhead.
        void OnContext(object source)
        {
            _previewToggle?.SetValueWithoutNotify(CineEditorContext.PreviewActive);
            if (source == this || _ruler == null) return;
            _playhead = CineEditorContext.Playhead;
            _ruler.Time = _playhead;
            _curves?.SetPlayhead(_playhead * TicksPerSecond);
            RepaintLanes();
        }

        void OnUndo() { if (_names != null) Rebuild(); }

        void OnSelection()
        {
            CinematicSequence found = null;
            if (Selection.activeObject is CinematicSequence s) found = s;
            else if (Selection.activeGameObject)
            {
                var player = Selection.activeGameObject.GetComponent<CinematicPlayer>();
                if (player) found = player.sequence;
            }
            if (found && found != _sequence) SetSequence(found);
        }

        // ---- layout ---------------------------------------------------------

        protected override void BuildContent(VisualElement content)
        {
            Toolbar.Add(new Button(AddTrackMenu) { text = "Add Track", tooltip = "Add a track to the sequence" });
            Toolbar.Add(new Button(AddBinding) { text = "Add Binding", tooltip = "Add a named object slot that tracks can animate" });
            _curvesToggle = new Toggle("Curves") { value = true, tooltip = "Show the curves of the selected section, with tangent handles for keys" };
            _curvesToggle.RegisterValueChangedCallback(e => { if (_curves != null) _curves.style.display = e.newValue ? DisplayStyle.Flex : DisplayStyle.None; });
            Toolbar.Add(_curvesToggle);
            _previewToggle = new Toggle("Preview") { tooltip = "Scrub the scene objects in the editor. Turning it off restores them. Needs a Cinematic Player in the scene that uses this sequence, with its bindings filled." };
            _previewToggle.RegisterValueChangedCallback(e =>
            {
                if (Application.isPlaying) { _previewToggle.SetValueWithoutNotify(false); return; }
                if (!CineEditorContext.SetPreview(e.newValue, this) && e.newValue)
                {
                    _previewToggle.SetValueWithoutNotify(false);
                    ShowNotification(new GUIContent("Preview needs a Cinematic Player in the scene that uses this sequence."));
                }
            });
            Toolbar.Add(_previewToggle);
            AddSearch(Toolbar, text => { _filter = text ?? ""; Rebuild(); });

            _sequenceField = new ObjectField("Sequence") { objectType = typeof(CinematicSequence), allowSceneObjects = false };
            _sequenceField.tooltip = "The cinematic sequence to edit. Selecting a sequence or a player also picks it.";
            _sequenceField.RegisterValueChangedCallback(e => SetSequence(e.newValue as CinematicSequence));
            content.Add(_sequenceField);

            var split = new VisualElement { style = { flexDirection = FlexDirection.Row, flexGrow = 1, minHeight = 120 } };
            _split = split;
            content.Add(split);
            // Drop animation clips, audio clips and sequences from the Project window: on a lane they
            // become sections, anywhere else they become new tracks.
            split.RegisterCallback<DragUpdatedEvent>(e => OnDragOver(e, -1));
            split.RegisterCallback<DragPerformEvent>(e => OnDropped(e, -1));

            var left = new VisualElement { style = { width = NameWidth, flexShrink = 0 } };
            left.Add(new Label("Tracks") { style = { height = 28, unityTextAlign = TextAnchor.MiddleLeft } });
            _names = new VisualElement();
            left.Add(_names);
            split.Add(left);

            var right = new VisualElement { style = { flexGrow = 1 } };
            _ruler = new TimelineStrip { Unit = "s", tooltip = "Drag to move the playhead. In Play mode this scrubs the player." };
            _ruler.style.height = 28;
            _ruler.TimeChanged += t =>
            {
                _playhead = t;
                CineEditorContext.SetPlayhead(t, this, scrubPlayer: false);
                Scrub(t);  // Play mode only; outside it the context drives the preview
                _curves?.SetPlayhead(t * TicksPerSecond);
                RepaintLanes();
            };
            right.Add(_ruler);
            _lanes = new VisualElement();
            right.Add(_lanes);
            split.Add(right);

            _dropHint = new Label("Drop animation clips, audio clips or cinematic sequences here to add them.")
            { style = { opacity = 0.6f, unityTextAlign = TextAnchor.MiddleCenter, height = 20 } };
            content.Add(_dropHint);

            _curves = new CineCurveView(() => { Touch(); }) { style = { minHeight = 190 } };
            content.Add(_curves);

            _props = new ScrollView { style = { maxHeight = 220 } };
            content.Add(_props);

            content.focusable = true;
            content.RegisterCallback<KeyDownEvent>(e =>
            {
                if (e.keyCode != KeyCode.Delete && e.keyCode != KeyCode.Backspace) return;
                if (e.target is TextField) return;
                DeleteSelectedSection();
                e.StopPropagation();
            });

            if (!_sequence) OnSelection();
            SetSequence(_sequence);
        }

        protected override void OnRefresh()
        {
            if (!_sequence) { Issues.Set(Array.Empty<AgesIssue>()); return; }
            Issues.Set(CinematicChecks.Sequence(_sequence));
            if (_sequence.Revision != _rebuiltRevision) Rebuild();
        }

        void SetSequence(CinematicSequence sequence)
        {
            _sequence = sequence;
            _so = sequence ? new SerializedObject(sequence) : null;
            _selTrack = _selSection = -1;
            _sequenceField?.SetValueWithoutNotify(sequence);
            CineEditorContext.SetSequence(sequence, this);
            Rebuild();
            Refresh();
        }

        double TicksPerSecond => _sequence ? Math.Max(1e-9, _sequence.TicksPerSecond) : 1;

        void Rebuild()
        {
            if (_names == null) return;
            _names.Clear();
            _lanes.Clear();
            _props.Clear();
            if (!_sequence)
            {
                var empty = new Label("Select a Cinematic Sequence, or create one with Assets > Create > AGES > Cinematics > Cinematic Sequence.");
                empty.AddToClassList("ages-empty");
                _names.Add(empty);
                return;
            }
            _so.Update();
            _rebuiltRevision = _sequence.Revision;
            double start = _sequence.startTick / TicksPerSecond, end = _sequence.endTick / TicksPerSecond;
            double pad = Math.Max(0.1, (end - start) * 0.03);
            _ruler.SetRange(start - pad, end + pad);
            _ruler.Time = _playhead;
            _ruler.SetRanges(new[] { new TimelineStrip.Range { Start = start, End = end, Label = "play range" } });

            if (_selTrack >= _sequence.tracks.Count) _selTrack = _selSection = -1;
            for (int t = 0; t < _sequence.tracks.Count; t++)
            {
                if (!Matches(t)) continue;
                _names.Add(NameRow(t));
                _lanes.Add(new Lane(this, t));
            }
            if (_sequence.tracks.Count == 0)
                _names.Add(new Label("No tracks yet. Use Add Track.") { style = { opacity = 0.7f } });
            BuildProps();
        }

        bool Matches(int t)
        {
            if (_filter.Length == 0) return true;
            return TrackLabel(t).IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0;
        }

        string TrackLabel(int t)
        {
            var track = _sequence.tracks[t];
            string who = track.binding >= 0 && track.binding < _sequence.bindings.Count
                ? _sequence.bindings[track.binding].name : "";
            string what = string.IsNullOrEmpty(track.propertyName) ? "" : "." + track.propertyName;
            return ObjectNames.NicifyVariableName(track.type.ToString()) + (who.Length > 0 ? " · " + who + what : "");
        }

        VisualElement NameRow(int t)
        {
            var track = _sequence.tracks[t];
            var row = new VisualElement { style = { flexDirection = FlexDirection.Row, height = LaneHeight, alignItems = Align.Center } };
            var mute = new Toggle { value = !track.muted, tooltip = "Play this track. Clear to mute it." };
            mute.RegisterValueChangedCallback(e =>
            {
                Undo.RecordObject(_sequence, "Mute cinematic track");
                track.muted = !e.newValue;
                Touch();
            });
            row.Add(mute);
            var label = new Label(TrackLabel(t)) { style = { flexGrow = 1, flexShrink = 1, overflow = Overflow.Hidden } };
            label.RegisterCallback<PointerDownEvent>(_ => { _selTrack = t; _selSection = -1; BuildProps(); RepaintLanes(); });
            row.Add(label);
            row.Add(new Button(() => DeleteTrack(t)) { text = "✕", tooltip = "Delete this track" });
            return row;
        }

        void RepaintLanes()
        {
            if (_lanes == null) return;
            foreach (var lane in _lanes.Children().OfType<Lane>()) lane.MarkDirtyRepaint();
        }

        void Touch()
        {
            EditorUtility.SetDirty(_sequence);
            _sequence.MarkEdited();
            _rebuiltRevision = _sequence.Revision;
            RepaintLanes();
        }

        // ---- editing --------------------------------------------------------

        static int ChannelCount(CineTrackType type) => type switch
        {
            CineTrackType.Transform => 9,
            CineTrackType.Color => 4,
            CineTrackType.Vector => 3,
            CineTrackType.Event or CineTrackType.Animation or CineTrackType.Audio or CineTrackType.CameraCut
                or CineTrackType.Sequence => 0,
            _ => 1,
        };

        static bool IsMaster(CineTrackType type) => type is CineTrackType.CameraCut or CineTrackType.Event
            or CineTrackType.Fade or CineTrackType.TimeDilation or CineTrackType.Sequence;

        void AddTrackMenu()
        {
            if (!_sequence) { ShowNotification(new GUIContent("Select a sequence first.")); return; }
            var menu = new GenericMenu();
            foreach (CineTrackType type in Enum.GetValues(typeof(CineTrackType)))
            {
                var captured = type;
                menu.AddItem(new GUIContent(ObjectNames.NicifyVariableName(type.ToString())), false, () => AddTrack(captured));
            }
            menu.ShowAsContext();
        }

        void AddBinding()
        {
            if (!_sequence) return;
            Undo.RecordObject(_sequence, "Add cinematic binding");
            _sequence.bindings.Add(new CineBinding { name = UniqueBindingName(), parent = -1 });
            Touch();
            Rebuild();
        }

        string UniqueBindingName()
        {
            string name = "Actor";
            for (int i = 2; _sequence.bindings.Any(b => b.name == name); i++) name = "Actor " + i;
            return name;
        }

        void AddTrack(CineTrackType type)
        {
            Undo.RecordObject(_sequence, "Add cinematic track");
            int binding = -1;
            if (!IsMaster(type))
            {
                if (_sequence.bindings.Count == 0)
                    _sequence.bindings.Add(new CineBinding { name = UniqueBindingName(), parent = -1 });
                binding = _sequence.bindings.Count - 1;
            }
            var track = new CineTrack { type = type, binding = binding };
            if (type == CineTrackType.Float) track.propertyName = "value";
            var section = new CineSection { startTick = _sequence.startTick, endTick = _sequence.endTick };
            for (int c = 0; c < ChannelCount(type); c++) section.channels.Add(new CineChannel());
            if (type == CineTrackType.Transform)
                for (int c = 6; c < 9; c++) { section.channels[c].hasDefault = true; section.channels[c].defaultValue = 1; }
            track.sections.Add(section);
            _sequence.tracks.Add(track);
            _selTrack = _sequence.tracks.Count - 1;
            _selSection = 0;
            Touch();
            Rebuild();
        }

        void DeleteTrack(int t)
        {
            if (t < 0 || t >= _sequence.tracks.Count) return;
            Undo.RecordObject(_sequence, "Delete cinematic track");
            _sequence.tracks.RemoveAt(t);
            _selTrack = _selSection = -1;
            Touch();
            Rebuild();
        }

        void DeleteSelectedSection()
        {
            if (!_sequence || _selTrack < 0 || _selSection < 0) return;
            var track = _sequence.tracks[_selTrack];
            if (_selSection >= track.sections.Count) return;
            Undo.RecordObject(_sequence, "Delete cinematic section");
            track.sections.RemoveAt(_selSection);
            _selSection = -1;
            Touch();
            Rebuild();
        }

        internal void AddSectionAt(int track, int tick)
        {
            Undo.RecordObject(_sequence, "Add cinematic section");
            var t = _sequence.tracks[track];
            var section = new CineSection { startTick = tick, endTick = tick + (int)TicksPerSecond };
            for (int c = 0; c < ChannelCount(t.type); c++) section.channels.Add(new CineChannel());
            t.sections.Add(section);
            _selTrack = track;
            _selSection = t.sections.Count - 1;
            Touch();
            BuildProps();
        }

        void AddKeysAtPlayhead()
        {
            if (!_sequence || _selTrack < 0 || _selSection < 0) return;
            var track = _sequence.tracks[_selTrack];
            var section = track.sections[_selSection];
            int tick = (int)Math.Round(_playhead * TicksPerSecond);
            Undo.RecordObject(_sequence, "Add cinematic key");
            if (track.type == CineTrackType.Event)
                section.events.Add(new CineEventKey { tick = tick, eventName = "event" });
            else
            {
                while (section.channels.Count < ChannelCount(track.type)) section.channels.Add(new CineChannel());
                foreach (var channel in section.channels)
                {
                    double value = channel.hasDefault ? channel.defaultValue : 0;
                    var before = channel.keys.Where(k => k.tick <= tick).OrderBy(k => k.tick).LastOrDefault();
                    if (channel.keys.Any(k => k.tick <= tick)) value = before.value;
                    channel.keys.RemoveAll(k => k.tick == tick);
                    channel.keys.Add(new CineKey { tick = tick, value = value, interpolation = CineInterpolation.Cubic, tangent = CineTangent.Auto });
                    channel.keys.Sort((a, b) => a.tick.CompareTo(b.tick));
                }
            }
            Touch();
            BuildProps();
        }

        void Scrub(double seconds)
        {
            if (!Application.isPlaying || !_sequence) return;
            foreach (var player in FindObjectsByType<CinematicPlayer>(FindObjectsInactive.Exclude))
                if (player.sequence == _sequence && player.Instance != null) player.SetTime(seconds, scrub: true);
        }

        void BuildProps()
        {
            _props.Clear();
            ShowCurves();
            if (!_sequence || _selTrack < 0 || _selTrack >= _sequence.tracks.Count) return;
            _so.Update();
            var track = _so.FindProperty("tracks").GetArrayElementAtIndex(_selTrack);
            var bar = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            bar.Add(new Label($"Track: {TrackLabel(_selTrack)}") { style = { flexGrow = 1, unityFontStyleAndWeight = FontStyle.Bold } });
            if (_selSection >= 0)
                bar.Add(new Button(AddKeysAtPlayhead)
                {
                    text = "Add keys at playhead",
                    tooltip = "Add a key to every channel of the selected section at the playhead time",
                });
            _props.Add(bar);
            var field = new PropertyField(_selSection >= 0 && _selSection < _sequence.tracks[_selTrack].sections.Count
                ? track.FindPropertyRelative("sections").GetArrayElementAtIndex(_selSection)
                : track);
            field.Bind(_so);
            field.RegisterCallback<SerializedPropertyChangeEvent>(_ => { _sequence.MarkEdited(); _rebuiltRevision = _sequence.Revision; RepaintLanes(); });
            _props.Add(field);
        }

        void ShowCurves()
        {
            if (_curves == null) return;
            CineSection section = null;
            CineTrackType type = CineTrackType.Float;
            if (_sequence && _selTrack >= 0 && _selTrack < _sequence.tracks.Count)
            {
                var track = _sequence.tracks[_selTrack];
                type = track.type;
                if (_selSection >= 0 && _selSection < track.sections.Count) section = track.sections[_selSection];
            }
            _curves.Show(_sequence, section, CineCurveView.ChannelNames(type), keepView: true);
            _curves.SetPlayhead(_playhead * TicksPerSecond);
        }

        // ---- drag and drop --------------------------------------------------

        double TickAtWorld(Vector2 world)
        {
            float x = _ruler.WorldToLocal(world).x;
            double width = Math.Max(1f, _ruler.contentRect.width);
            return (_ruler.Start + x / width * (_ruler.End - _ruler.Start)) * TicksPerSecond;
        }

        static UnityEngine.Object[] Dragged() => DragAndDrop.objectReferences ?? Array.Empty<UnityEngine.Object>();

        bool AnyUsable(UnityEngine.Object[] objects) => objects.Any(o => o && CineDrop.TrackFor(o, out _));

        void OnDragOver(DragUpdatedEvent e, int track)
        {
            if (!_sequence) return;
            var objects = Dragged();
            bool ok = track >= 0
                ? objects.Any(o => o && CineDrop.Accepts(_sequence.tracks[track].type, o))
                : AnyUsable(objects);
            if (!ok) return;
            DragAndDrop.visualMode = DragAndDropVisualMode.Copy;
            e.StopPropagation();
        }

        void OnDropped(DragPerformEvent e, int track)
        {
            if (!_sequence) return;
            var objects = Dragged();
            int tick = (int)Math.Round(TickAtWorld(e.mousePosition));
            tick = Math.Max(_sequence.startTick, tick);
            if (track >= 0 && !objects.Any(o => o && CineDrop.Accepts(_sequence.tracks[track].type, o))) track = -1;
            if (track < 0 && !AnyUsable(objects)) return;
            DragAndDrop.AcceptDrag();
            DropAssets(track, objects, tick);
            e.StopPropagation();
        }

        /// <summary>Add dropped assets: as sections of `track`, or on new tracks when `track` is -1.</summary>
        internal int DropAssets(int track, UnityEngine.Object[] objects, int tick)
        {
            if (!_sequence) return 0;
            Undo.RecordObject(_sequence, "Add cinematic clips");
            int added;
            if (track >= 0)
            {
                added = CineDrop.DropOnTrack(_sequence, track, objects, tick);
                _selTrack = track;
                _selSection = _sequence.tracks[track].sections.Count - 1;
            }
            else
            {
                int before = _sequence.tracks.Count;
                added = CineDrop.DropOnEmpty(_sequence, objects, tick);
                if (_sequence.tracks.Count > before)
                {
                    _selTrack = _sequence.tracks.Count - 1;
                    _selSection = _sequence.tracks[_selTrack].sections.Count - 1;
                }
            }
            Touch();
            Rebuild();
            return added;
        }

        // ---- lane -----------------------------------------------------------

        internal void SelectSection(int track, int section)
        {
            _selTrack = track;
            _selSection = section;
            BuildProps();
            RepaintLanes();
        }

        internal CinematicSequence Sequence => _sequence;
        internal double PlayheadSeconds => _playhead;
        internal int SelectedTrack => _selTrack;
        internal int SelectedSection => _selSection;
        internal double ViewStart => _ruler.Start;
        internal double ViewEnd => _ruler.End;
        internal void Edited() => Touch();

        /// <summary>Ticks in one display frame; sections snap to it.</summary>
        internal double FrameTicks
        {
            get
            {
                var s = _sequence;
                if (s == null || s.displayRate.x <= 0 || s.displayRate.y <= 0 || s.tickRate.y <= 0) return 0;
                return (double)s.tickRate.x * s.displayRate.y / ((double)s.tickRate.y * s.displayRate.x);
            }
        }

        sealed class Lane : VisualElement
        {
            enum Mode { None, Move, Left, Right }

            static readonly CustomStyleProperty<Color> s_Accent = new CustomStyleProperty<Color>("--ages-accent");
            static readonly CustomStyleProperty<Color> s_Ok = new CustomStyleProperty<Color>("--ages-ok");
            static readonly CustomStyleProperty<Color> s_Off = new CustomStyleProperty<Color>("--ages-off");
            static readonly CustomStyleProperty<Color> s_Panel = new CustomStyleProperty<Color>("--ages-panel");
            static readonly CustomStyleProperty<Color> s_Border = new CustomStyleProperty<Color>("--ages-panel-border");
            static readonly CustomStyleProperty<Color> s_Playhead = new CustomStyleProperty<Color>("--timeline-playhead");

            readonly CinematicEditorWindow _w;
            readonly int _track;
            Color _accent = new Color(0.3f, 0.6f, 1f), _ok = new Color(0.4f, 0.8f, 0.4f), _off = Color.gray;
            Color _panel = new Color(0, 0, 0, 0.15f), _border = Color.gray, _head = Color.cyan;
            Mode _mode;
            int _section, _grabTick, _origStart, _origEnd;

            public Lane(CinematicEditorWindow window, int track)
            {
                _w = window;
                _track = track;
                style.height = LaneHeight;
                tooltip = "Drag a section to move it, drag its ends to resize it, double-click empty space to add a section. Drop a clip or sequence from the Project window to add it.";
                generateVisualContent += Draw;
                RegisterCallback<CustomStyleResolvedEvent>(e =>
                {
                    e.customStyle.TryGetValue(s_Accent, out _accent);
                    e.customStyle.TryGetValue(s_Ok, out _ok);
                    e.customStyle.TryGetValue(s_Off, out _off);
                    e.customStyle.TryGetValue(s_Panel, out _panel);
                    e.customStyle.TryGetValue(s_Border, out _border);
                    e.customStyle.TryGetValue(s_Playhead, out _head);
                    MarkDirtyRepaint();
                });
                RegisterCallback<DragUpdatedEvent>(e => _w.OnDragOver(e, _track));
                RegisterCallback<DragPerformEvent>(e => _w.OnDropped(e, _track));
                RegisterCallback<PointerDownEvent>(OnDown);
                RegisterCallback<PointerMoveEvent>(OnMove);
                RegisterCallback<PointerUpEvent>(OnUp);
            }

            CineTrack Track => _w.Sequence.tracks[_track];
            float X(double tick) =>
                (float)((tick / _w.TicksPerSecond - _w.ViewStart) / (_w.ViewEnd - _w.ViewStart) * contentRect.width);
            double Tick(float x) =>
                (_w.ViewStart + x / Math.Max(1f, contentRect.width) * (_w.ViewEnd - _w.ViewStart)) * _w.TicksPerSecond;
            int Snap(double tick)
            {
                double f = _w.FrameTicks;
                return (int)Math.Round(f > 0 ? Math.Round(tick / f) * f : tick);
            }

            static void Box(Painter2D p, float x, float y, float w, float h)
            {
                p.BeginPath();
                p.MoveTo(new Vector2(x, y));
                p.LineTo(new Vector2(x + w, y));
                p.LineTo(new Vector2(x + w, y + h));
                p.LineTo(new Vector2(x, y + h));
                p.ClosePath();
            }

            void Draw(MeshGenerationContext ctx)
            {
                var r = contentRect;
                if (r.width < 2 || _w.Sequence == null || _track >= _w.Sequence.tracks.Count) return;
                var p = ctx.painter2D;
                p.fillColor = _panel;
                Box(p, 0, 1, r.width, r.height - 2);
                p.Fill();

                var track = Track;
                for (int i = 0; i < track.sections.Count; i++)
                {
                    var s = track.sections[i];
                    float x0 = X(s.startTick), x1 = X(s.endTick);
                    bool selected = _w.SelectedTrack == _track && _w.SelectedSection == i;
                    var color = track.muted || !s.active ? _off : _accent;
                    p.fillColor = new Color(color.r, color.g, color.b, selected ? 0.9f : 0.55f);
                    Box(p, x0, 3, Mathf.Max(2, x1 - x0), r.height - 6);
                    p.Fill();
                    p.strokeColor = selected ? _ok : _border;
                    p.lineWidth = selected ? 2 : 1;
                    p.Stroke();

                    // ease-in and ease-out spans
                    p.strokeColor = new Color(1, 1, 1, 0.5f);
                    p.lineWidth = 1;
                    p.BeginPath();
                    if (s.easeInTicks > 0) { p.MoveTo(new Vector2(x0, r.height - 3)); p.LineTo(new Vector2(X(s.startTick + s.easeInTicks), 3)); }
                    if (s.easeOutTicks > 0) { p.MoveTo(new Vector2(X(s.endTick - s.easeOutTicks), 3)); p.LineTo(new Vector2(x1, r.height - 3)); }
                    p.Stroke();

                    // key ticks
                    p.fillColor = Color.white;
                    foreach (var c in s.channels)
                        foreach (var k in c.keys) KeyMark(p, X(k.tick), r.height * 0.5f);
                    foreach (var e in s.events) KeyMark(p, X(e.tick), r.height * 0.5f);
                }

                float xh = (float)((_w.PlayheadSeconds - _w.ViewStart) / (_w.ViewEnd - _w.ViewStart) * r.width);
                p.strokeColor = _head;
                p.lineWidth = 1;
                p.BeginPath();
                p.MoveTo(new Vector2(xh, 0));
                p.LineTo(new Vector2(xh, r.height));
                p.Stroke();
            }

            static void KeyMark(Painter2D p, float x, float y)
            {
                p.BeginPath();
                p.MoveTo(new Vector2(x, y - 4));
                p.LineTo(new Vector2(x + 4, y));
                p.LineTo(new Vector2(x, y + 4));
                p.LineTo(new Vector2(x - 4, y));
                p.ClosePath();
                p.Fill();
            }

            int Hit(float x)
            {
                var sections = Track.sections;
                for (int i = sections.Count - 1; i >= 0; i--)
                    if (x >= X(sections[i].startTick) - 2 && x <= X(sections[i].endTick) + 2) return i;
                return -1;
            }

            void OnDown(PointerDownEvent e)
            {
                if (e.button != 0 || _w.Sequence == null) return;
                float x = e.localPosition.x;
                int hit = Hit(x);
                if (hit < 0)
                {
                    if (e.clickCount >= 2) _w.AddSectionAt(_track, Snap(Tick(x)));
                    else { _w.SelectSection(_track, -1); }
                    MarkDirtyRepaint();
                    return;
                }
                var s = Track.sections[hit];
                _section = hit;
                _origStart = s.startTick;
                _origEnd = s.endTick;
                _grabTick = Snap(Tick(x));
                _mode = Mathf.Abs(x - X(s.startTick)) < 6 ? Mode.Left : Mathf.Abs(x - X(s.endTick)) < 6 ? Mode.Right : Mode.Move;
                Undo.RecordObject(_w.Sequence, "Edit cinematic section");
                _w.SelectSection(_track, hit);
                this.CapturePointer(e.pointerId);
                e.StopPropagation();
            }

            void OnMove(PointerMoveEvent e)
            {
                if (_mode == Mode.None || !this.HasPointerCapture(e.pointerId)) return;
                var s = Track.sections[_section];
                int tick = Snap(Tick(e.localPosition.x));
                switch (_mode)
                {
                    case Mode.Move:
                        int d = tick - _grabTick;
                        s.startTick = _origStart + d;
                        s.endTick = _origEnd + d;
                        break;
                    case Mode.Left: s.startTick = Math.Min(tick, _origEnd - 1); break;
                    case Mode.Right: s.endTick = Math.Max(tick, _origStart + 1); break;
                }
                _w.Edited();
            }

            void OnUp(PointerUpEvent e)
            {
                if (_mode == Mode.None) return;
                _mode = Mode.None;
                this.ReleasePointer(e.pointerId);
                _w.BuildPropsPublic();
            }
        }

        internal void BuildPropsPublic() => BuildProps();
        internal CineCurveView Curves => _curves;
        internal void SelectForTest(int track, int section) => SelectSection(track, section);
    }
}
