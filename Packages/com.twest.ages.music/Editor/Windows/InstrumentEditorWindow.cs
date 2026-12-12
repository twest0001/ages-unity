// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Music.EditorTools
{
    /// <summary>Key and velocity map of an instrument: drop clips to add zones, drag zones and their edges, audition on a keyboard.</summary>
    [AgesCapture(1000, 640, Name = "music-instrument-editor")]
    internal sealed class InstrumentEditorWindow : AgesWindow
    {
        protected override string SystemName => MusicSystem.Name;
        protected override string SystemPackage => MusicStyles.Package;
        protected override string DocsUrl => MusicStyles.Docs;
        protected override int RefreshMs => 250;

        const int FirstKey = 36, LastKey = 84;

        [SerializeField] AgesInstrument _instrument;
        int _selected = -1;
        string _stamp;
        VisualElement _map, _detail;
        ObjectField _field;
        Label _count;
        SerializedObject _so;

        [AgesTool(MusicStyles.Package, "Instrument Editor", Description = "Map audio clips to keys and velocities", Order = 5)]
        public static InstrumentEditorWindow OpenTool() => GetWindow<InstrumentEditorWindow>();

        [MenuItem("Window/AGES/Music/Instrument Editor", priority = 2000)]
        static void OpenMenu() => OpenTool();

        public static void Open(AgesInstrument instrument)
        {
            var w = GetWindow<InstrumentEditorWindow>();
            w._instrument = instrument;
            w._selected = -1;
            w.Rebuild();
        }

        void OnEnable() => titleContent = new GUIContent("Instrument Editor", MusicStyles.Icon("AgesInstrument"));

        AgesInstrument Current
        {
            get
            {
                if (_instrument == null) _instrument = Selection.activeObject as AgesInstrument;
                if (_instrument == null)
                {
                    // Nothing selected: open the instrument with the most zones.
                    _instrument = AssetDatabase.FindAssets("t:AgesInstrument")
                        .Select(g => AssetDatabase.LoadAssetAtPath<AgesInstrument>(AssetDatabase.GUIDToAssetPath(g)))
                        .Where(i => i != null).OrderByDescending(i => i.zones.Length).FirstOrDefault();
                }
                return _instrument;
            }
        }

        protected override void BuildContent(VisualElement content)
        {
            content.With();
            Toolbar.Add(new Button(() => Audition(60)) { text = "Audition C4", tooltip = "Render middle C through the library and play it" });
            Toolbar.Add(new Button(MusicAudition.Stop) { text = "Stop" });

            var top = new VisualElement();
            top.AddToClassList("ages-row");
            _field = new ObjectField("Instrument") { objectType = typeof(AgesInstrument), allowSceneObjects = false, value = Current };
            _field.AddToClassList("ages-grow");
            _field.RegisterValueChangedCallback(e =>
            {
                _instrument = e.newValue as AgesInstrument;
                _selected = -1;
                Rebuild();
            });
            top.Add(_field);
            _count = new Label();
            _count.AddToClassList("ages-muted");
            top.Add(_count);
            content.Add(top);

            var body = new VisualElement();
            body.AddToClassList("ages-row");
            body.AddToClassList("ages-grow");
            body.style.alignItems = Align.Stretch;
            var left = new VisualElement();
            left.AddToClassList("ages-grow");
            _map = new VisualElement();
            _map.AddToClassList("ages-music-map");
            _map.RegisterCallback<PointerDownEvent>(e => { if (e.target == _map) { _selected = -1; Rebuild(); } });
            _map.RegisterCallback<DragUpdatedEvent>(OnDragUpdated);
            _map.RegisterCallback<DragPerformEvent>(OnDragPerform);
            left.Add(_map);
            var hint = new Label("Drop audio clips on the map to add zones. Drag a zone to move it, its left or right edge to resize it. Height is velocity.");
            hint.AddToClassList("ages-muted");
            hint.style.whiteSpace = WhiteSpace.Normal;
            left.Add(hint);
            left.Add(Keyboard());
            body.Add(left);

            _detail = new VisualElement();
            _detail.style.width = 290;
            _detail.style.flexShrink = 0;
            _detail.style.marginLeft = 8;
            body.Add(_detail);
            content.Add(body);
            if (_selected < 0 && Current != null && Current.zones.Length > 0) _selected = 0;
            Rebuild();
        }

        VisualElement Keyboard()
        {
            var keys = new VisualElement();
            keys.AddToClassList("ages-music-keys");
            for (int n = FirstKey; n <= LastKey; n++)
            {
                int note = n;
                var key = new Button(() => Audition(note)) { text = n % 12 == 0 ? MusicNames.Note(n) : "", tooltip = MusicNames.Note(n) };
                key.AddToClassList("ages-music-key");
                if (MusicNames.IsBlack(n)) key.AddToClassList("ages-music-key--black");
                keys.Add(key);
            }
            return keys;
        }

        void Audition(int note)
        {
            try
            {
                var i = Current;
                if (i == null) { ShowNotification(new GUIContent("Choose an instrument first.")); return; }
                MusicAudition.Play(MusicPreview.Note(i, note, 100));
            }
            catch (Exception e) { ShowNotification(new GUIContent(e.Message)); }
        }

        protected override void OnRefresh()
        {
            var i = Current;
            if (i == null) { Issues.Set(Array.Empty<AgesIssue>()); return; }
            string stamp = EditorJsonUtility.ToJson(i);
            if (stamp != _stamp) Rebuild();
            Issues.Set(InstrumentChecks.Validate(i));
        }

        protected override string StatusText() => base.StatusText() + (Current != null ? $" · {Current.name}" : " · no instrument");

        void Rebuild()
        {
            if (_map == null) return;
            var i = Current;
            _stamp = i != null ? EditorJsonUtility.ToJson(i) : null;
            _so = i != null ? new SerializedObject(i) : null;
            if (_field != null && _field.value != i) _field.SetValueWithoutNotify(i);
            _map.Clear();
            _detail.Clear();
            if (i == null)
            {
                _count.text = "";
                _map.Add(new Label("No instrument. Create one: Assets > Create > AGES > Music > Instrument."));
                return;
            }
            _count.text = $"{i.zones.Length} zones";
            for (int octave = 0; octave <= 10; octave++)
            {
                float x = octave * 12 / 128f * 100f;
                var line = new VisualElement();
                line.AddToClassList("ages-music-octave");
                line.style.left = Length.Percent(x);
                _map.Add(line);
                var label = new Label("C" + (octave - 1));
                label.AddToClassList("ages-music-octave-label");
                label.style.left = Length.Percent(x + 0.3f);
                _map.Add(label);
            }
            for (int z = 0; z < i.zones.Length; z++) _map.Add(ZoneView(i, z));
            BuildDetail(i);
        }

        VisualElement ZoneView(AgesInstrument instrument, int index)
        {
            var z = instrument.zones[index];
            var view = new VisualElement { tooltip = z.clip != null ? z.clip.name : "no clip" };
            view.AddToClassList("ages-music-zone");
            if (index == _selected) view.AddToClassList("ages-music-zone--selected");
            Place(view, z);
            var name = new Label(z.clip != null ? z.clip.name : "(no clip)") { pickingMode = PickingMode.Ignore };
            name.style.fontSize = 10;
            name.style.overflow = Overflow.Hidden;
            view.Add(name);
            view.RegisterCallback<PointerDownEvent>(e =>
            {
                _selected = index;
                BeginDrag(view, instrument, index, e, 0);
                e.StopPropagation();
            });
            foreach (int side in new[] { -1, 1 })
            {
                var edge = new VisualElement();
                edge.style.position = Position.Absolute;
                edge.style.top = 0;
                edge.style.bottom = 0;
                edge.style.width = 5;
                if (side < 0) edge.style.left = 0; else edge.style.right = 0;
                int s = side;
                edge.RegisterCallback<PointerDownEvent>(e =>
                {
                    _selected = index;
                    BeginDrag(view, instrument, index, e, s);
                    e.StopPropagation();
                });
                view.Add(edge);
            }
            return view;
        }

        static void Place(VisualElement view, AgesInstrument.Zone z)
        {
            float lo = Mathf.Min(z.minNote, z.maxNote), hi = Mathf.Max(z.minNote, z.maxNote);
            float vlo = Mathf.Min(z.minVelocity, z.maxVelocity), vhi = Mathf.Max(z.minVelocity, z.maxVelocity);
            view.style.left = Length.Percent(lo / 128f * 100f);
            view.style.width = Length.Percent((hi - lo + 1) / 128f * 100f);
            view.style.top = Length.Percent((1 - vhi / 127f) * 100f);
            view.style.height = Length.Percent((vhi - vlo + 1) / 127f * 100f);
        }

        // side: 0 moves the zone, -1 drags its lowest key, 1 its highest.
        void BeginDrag(VisualElement view, AgesInstrument instrument, int index, PointerDownEvent down, int side)
        {
            Undo.RecordObject(instrument, side == 0 ? "Move Zone" : "Resize Zone");
            var z = instrument.zones[index];
            int startLo = z.minNote, startHi = z.maxNote;
            float startX = down.position.x;
            var target = (VisualElement)down.currentTarget;
            target.CapturePointer(down.pointerId);
            EventCallback<PointerMoveEvent> move = null;
            EventCallback<PointerUpEvent> up = null;
            move = e =>
            {
                if (!target.HasPointerCapture(e.pointerId)) return;
                int delta = Mathf.RoundToInt((e.position.x - startX) / Mathf.Max(1, _map.worldBound.width) * 128f);
                var zone = instrument.zones[index];
                if (side == 0)
                {
                    int d = Mathf.Clamp(delta, -startLo, 127 - startHi);
                    zone.minNote = startLo + d;
                    zone.maxNote = startHi + d;
                }
                else if (side < 0) zone.minNote = Mathf.Clamp(startLo + delta, 0, zone.maxNote);
                else zone.maxNote = Mathf.Clamp(startHi + delta, zone.minNote, 127);
                instrument.zones[index] = zone;
                EditorUtility.SetDirty(instrument);
                Place(view, zone);
            };
            up = e =>
            {
                target.ReleasePointer(e.pointerId);
                target.UnregisterCallback(move);
                target.UnregisterCallback(up);
                Rebuild();
            };
            target.RegisterCallback(move);
            target.RegisterCallback(up);
            foreach (var other in _map.Children()) other.RemoveFromClassList("ages-music-zone--selected");
            view.AddToClassList("ages-music-zone--selected");
        }

        void BuildDetail(AgesInstrument instrument)
        {
            var card = new AgesCard(_selected >= 0 && _selected < instrument.zones.Length ? $"Zone {_selected + 1}" : "Zone");
            if (_selected < 0 || _selected >= instrument.zones.Length)
            {
                var none = new Label("Select a zone on the map to edit its clip, keys, velocity, gain and pan.");
                none.style.whiteSpace = WhiteSpace.Normal;
                none.AddToClassList("ages-muted");
                card.Add(none);
            }
            else
            {
                var property = _so.FindProperty("zones").GetArrayElementAtIndex(_selected);
                var end = property.GetEndProperty();
                var it = property.Copy();
                bool enter = true;
                while (it.NextVisible(enter) && !SerializedProperty.EqualContents(it, end))
                {
                    enter = false;
                    var f = new PropertyField(it.Copy());
                    f.Bind(_so);
                    card.Add(f);
                }
                int index = _selected;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.Add(new Button(() => Mutate("Duplicate Zone", z => z.Insert(index + 1, z[index]))) { text = "Duplicate" });
                row.Add(new Button(() => { _selected = -1; Mutate("Remove Zone", z => z.RemoveAt(index)); }) { text = "Remove" });
                card.Add(row);
            }
            _detail.Add(card);
        }

        void Mutate(string name, Action<System.Collections.Generic.List<AgesInstrument.Zone>> change)
        {
            var i = Current;
            Undo.RecordObject(i, name);
            var list = i.zones.ToList();
            change(list);
            i.zones = list.ToArray();
            EditorUtility.SetDirty(i);
            Rebuild();
        }

        void OnDragUpdated(DragUpdatedEvent e)
        {
            if (Current != null && DragAndDrop.objectReferences.Any(o => o is AudioClip)) DragAndDrop.visualMode = DragAndDropVisualMode.Copy;
        }

        void OnDragPerform(DragPerformEvent e)
        {
            var i = Current;
            if (i == null) return;
            var clips = DragAndDrop.objectReferences.OfType<AudioClip>().ToList();
            if (clips.Count == 0) return;
            DragAndDrop.AcceptDrag();
            int note = Mathf.Clamp((int)(e.localMousePosition.x / Mathf.Max(1, _map.contentRect.width) * 128f), 0, 127);
            using (AgesUndo.Group("Add Zones"))
            {
                Undo.RecordObject(i, "Add Zones");
                var list = i.zones.ToList();
                for (int c = 0; c < clips.Count; c++)
                {
                    int root = Mathf.Clamp(note + c * 5, 0, 127);
                    list.Add(new AgesInstrument.Zone
                    {
                        clip = clips[c], rootNote = root, minNote = Mathf.Max(0, root - 2), maxNote = Mathf.Min(127, root + 2),
                        minVelocity = 1, maxVelocity = 127,
                    });
                }
                i.zones = list.ToArray();
                EditorUtility.SetDirty(i);
            }
            _selected = i.zones.Length - 1;
            Rebuild();
        }
    }
}
