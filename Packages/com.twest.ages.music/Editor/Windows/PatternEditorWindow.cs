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
    /// <summary>Step grid of a pattern: click a cell to turn a step on, shift-click to tie it; audition through an instrument.</summary>
    [AgesCapture(1000, 600, Name = "music-pattern-editor")]
    internal sealed class PatternEditorWindow : AgesWindow
    {
        protected override string SystemName => MusicSystem.Name;
        protected override string SystemPackage => MusicStyles.Package;
        protected override string DocsUrl => MusicStyles.Docs;
        protected override int RefreshMs => 100;

        [SerializeField] AgesPattern _pattern;
        [SerializeField] AgesInstrument _instrument;
        int _page;
        string _stamp;
        double _playStart = -1, _playLength;
        VisualElement _grid;
        Label _pageLabel, _count;
        ObjectField _patternField, _instrumentField;

        [AgesTool(MusicStyles.Package, "Pattern Editor", Description = "Write step sequencer patterns", Order = 6)]
        public static PatternEditorWindow OpenTool() => GetWindow<PatternEditorWindow>();

        [MenuItem("Window/AGES/Music/Pattern Editor", priority = 2001)]
        static void OpenMenu() => OpenTool();

        public static void Open(AgesPattern pattern)
        {
            var w = GetWindow<PatternEditorWindow>();
            w._pattern = pattern;
            w._page = 0;
            w.Rebuild();
        }

        void OnEnable() => titleContent = new GUIContent("Pattern Editor", MusicStyles.Icon("AgesPattern"));

        AgesPattern Pattern
        {
            get
            {
                if (_pattern == null) _pattern = Selection.activeObject as AgesPattern;
                if (_pattern == null) _pattern = First<AgesPattern>();
                return _pattern;
            }
        }

        AgesInstrument Instrument
        {
            get
            {
                if (_instrument == null) _instrument = Selection.activeObject as AgesInstrument;
                if (_instrument == null) _instrument = First<AgesInstrument>();
                return _instrument;
            }
        }

        static T First<T>() where T : UnityEngine.Object
        {
            string guid = AssetDatabase.FindAssets("t:" + typeof(T).Name).FirstOrDefault();
            return guid == null ? null : AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(guid));
        }

        protected override void BuildContent(VisualElement content)
        {
            content.With();
            Toolbar.Add(new Button(Play) { text = "Play", tooltip = "Render the pattern through the library and play it" });
            Toolbar.Add(new Button(() => { MusicAudition.Stop(); _playStart = -1; }) { text = "Stop" });

            var top = new VisualElement();
            top.AddToClassList("ages-row");
            _patternField = new ObjectField("Pattern") { objectType = typeof(AgesPattern), allowSceneObjects = false, value = Pattern };
            _patternField.AddToClassList("ages-grow");
            _patternField.RegisterValueChangedCallback(e => { _pattern = e.newValue as AgesPattern; _page = 0; Rebuild(); });
            _instrumentField = new ObjectField("Instrument") { objectType = typeof(AgesInstrument), allowSceneObjects = false, value = Instrument };
            _instrumentField.AddToClassList("ages-grow");
            _instrumentField.RegisterValueChangedCallback(e => _instrument = e.newValue as AgesInstrument);
            top.Add(_patternField);
            top.Add(_instrumentField);
            content.Add(top);

            var pages = new VisualElement();
            pages.AddToClassList("ages-row");
            pages.Add(new Button(() => SetPage(_page - 1)) { text = "<" });
            _pageLabel = new Label();
            pages.Add(_pageLabel);
            pages.Add(new Button(() => SetPage(_page + 1)) { text = ">" });
            _count = new Label();
            _count.AddToClassList("ages-muted");
            _count.AddToClassList("ages-grow");
            pages.Add(_count);
            pages.Add(new Button(() => AddRow(1)) { text = "+ row" });
            pages.Add(new Button(() => AddRow(-1)) { text = "- row" });
            content.Add(pages);

            var scroll = new ScrollView(ScrollViewMode.VerticalAndHorizontal);
            scroll.AddToClassList("ages-grow");
            _grid = new VisualElement();
            _grid.AddToClassList("ages-music-grid");
            scroll.Add(_grid);
            content.Add(scroll);
            var hint = new Label("Click a cell to turn a step on. Shift-click ties it to the previous note. Every change can be undone.");
            hint.AddToClassList("ages-muted");
            content.Add(hint);
            Rebuild();
        }

        void SetPage(int page)
        {
            var p = Pattern;
            if (p == null) return;
            _page = Mathf.Clamp(page, 0, Mathf.Max(0, p.pages - 1));
            Rebuild();
        }

        float StepSeconds()
        {
            switch (Pattern.step)
            {
                case MusicQuantize.ThirtySecond: return 0.0625f;
                case MusicQuantize.Eighth: case MusicQuantize.Quarter: return 0.25f;
                case MusicQuantize.Beat: return 0.5f;
                default: return 0.125f;
            }
        }

        void Play()
        {
            try
            {
                var p = Pattern;
                if (p == null || Instrument == null) { ShowNotification(new GUIContent("Choose a pattern and an instrument.")); return; }
                _playLength = Mathf.Min(8f, StepSeconds() * p.stepsPerPage * p.pages);
                MusicAudition.Play(MusicPreview.Pattern(p, Instrument, (float)_playLength));
                _playStart = EditorApplication.timeSinceStartup;
            }
            catch (Exception e) { ShowNotification(new GUIContent(e.Message)); }
        }

        protected override void OnRefresh()
        {
            var p = Pattern;
            if (p == null) { Issues.Set(Array.Empty<AgesIssue>()); return; }
            string stamp = EditorJsonUtility.ToJson(p);
            if (stamp != _stamp) Rebuild();
            Issues.Set(PatternChecks.Validate(p));
            UpdateHead();
        }

        protected override string StatusText() => base.StatusText() + (Pattern != null ? $" · {Pattern.name}" : " · no pattern");

        int HeadStep()
        {
            if (_playStart < 0 || Pattern == null) return -1;
            double t = EditorApplication.timeSinceStartup - _playStart;
            if (t > _playLength) { _playStart = -1; return -1; }
            return (int)(t / StepSeconds()) % Mathf.Max(1, Pattern.stepsPerPage * Pattern.pages);
        }

        void UpdateHead()
        {
            if (_grid == null || Pattern == null) return;
            int head = HeadStep();
            int onPage = head - _page * Pattern.stepsPerPage;
            foreach (var row in _grid.Children())
            {
                int s = 0;
                foreach (var cell in row.Children().Where(c => c is Button))
                {
                    cell.EnableInClassList("ages-music-cell--head", head >= 0 && s == onPage);
                    s++;
                }
            }
        }

        void Rebuild()
        {
            if (_grid == null) return;
            var p = Pattern;
            _stamp = p != null ? EditorJsonUtility.ToJson(p) : null;
            if (_patternField != null && _patternField.value != p) _patternField.SetValueWithoutNotify(p);
            if (_instrumentField != null && _instrumentField.value != Instrument) _instrumentField.SetValueWithoutNotify(Instrument);
            _grid.Clear();
            if (p == null)
            {
                _pageLabel.text = "";
                _count.text = "";
                _grid.Add(new Label("No pattern. Create one: Assets > Create > AGES > Music > Pattern."));
                return;
            }
            _page = Mathf.Clamp(_page, 0, Mathf.Max(0, p.pages - 1));
            int perPage = Mathf.Max(0, p.pages > 0 ? p.rows.Length / p.pages : 0);
            _pageLabel.text = $"Page {_page + 1} of {p.pages}";
            _count.text = $"{perPage} rows · {p.stepsPerPage} steps a page · step {p.step}";
            for (int r = 0; r < perPage; r++)
            {
                int index = _page * perPage + r;
                if (index >= p.rows.Length) break;
                _grid.Add(RowView(p, index));
            }
        }

        VisualElement RowView(AgesPattern p, int index)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-music-gridrow");
            var data = p.rows[index];
            var note = new IntegerField { value = data.note, tooltip = "MIDI note: " + MusicNames.Note(data.note) };
            note.AddToClassList("ages-music-numfield");
            note.RegisterValueChangedCallback(e => Edit(p, "Change Row Note", () => { var d = p.rows[index]; d.note = Mathf.Clamp(e.newValue, 0, 127); p.rows[index] = d; }, false));
            var name = new Label(MusicNames.Note(data.note));
            name.AddToClassList("ages-music-rowname");
            name.AddToClassList("ages-mono");
            name.style.width = 34;
            var velocity = new IntegerField { value = data.velocity, tooltip = "Velocity 1 to 127" };
            velocity.AddToClassList("ages-music-numfield");
            velocity.RegisterValueChangedCallback(e => Edit(p, "Change Row Velocity", () => { var d = p.rows[index]; d.velocity = Mathf.Clamp(e.newValue, 1, 127); p.rows[index] = d; }, false));
            var mute = new Toggle { text = "M", value = data.muted, tooltip = "Mute this row" };
            mute.RegisterValueChangedCallback(e => Edit(p, "Mute Row", () => { var d = p.rows[index]; d.muted = e.newValue; p.rows[index] = d; }, false));
            row.Add(note);
            row.Add(name);
            row.Add(velocity);
            row.Add(mute);
            for (int s = 0; s < p.stepsPerPage; s++)
            {
                int step = s;
                var cell = new Button { tooltip = $"Step {s + 1}" };
                cell.AddToClassList("ages-music-cell");
                if (s % 4 == 3) cell.AddToClassList("ages-music-cell--quarter");
                if ((data.on >> s & 1) != 0) cell.AddToClassList("ages-music-cell--on");
                else if ((data.tie >> s & 1) != 0) cell.AddToClassList("ages-music-cell--tie");
                cell.RegisterCallback<ClickEvent>(e =>
                {
                    bool tie = e.shiftKey;
                    Edit(p, tie ? "Tie Step" : "Toggle Step", () =>
                    {
                        var d = p.rows[index];
                        ulong bit = 1UL << step;
                        if (tie) { d.tie ^= bit; d.on &= ~bit; } else { d.on ^= bit; d.tie &= ~bit; }
                        p.rows[index] = d;
                    }, true);
                });
                row.Add(cell);
            }
            return row;
        }

        void Edit(AgesPattern p, string name, Action change, bool rebuild)
        {
            Undo.RecordObject(p, name);
            change();
            EditorUtility.SetDirty(p);
            _stamp = EditorJsonUtility.ToJson(p);
            if (rebuild) Rebuild();
        }

        void AddRow(int delta)
        {
            var p = Pattern;
            if (p == null) return;
            int pages = Mathf.Max(1, p.pages), per = p.rows.Length / pages, next = per + delta;
            if (next < 0 || next > 64) return;
            Undo.RecordObject(p, delta > 0 ? "Add Row" : "Remove Row");
            var rows = new AgesPattern.Row[next * pages];
            for (int page = 0; page < pages; page++)
                for (int r = 0; r < next; r++)
                    rows[page * next + r] = r < per ? p.rows[page * per + r] : new AgesPattern.Row { note = 60, velocity = 100 };
            p.rows = rows;
            EditorUtility.SetDirty(p);
            Rebuild();
        }
    }
}
