// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Motion.EditorTools
{
    /// <summary>
    /// What a Motion Matcher is doing in Play mode: the clip it plays, the best
    /// candidates of its last search with their cost per channel, the cost over
    /// time, and the searched trajectory in the Scene view.
    /// </summary>
    [AgesCapture(960, 600, Name = "motion-matching-debugger")]
    public sealed unsafe class AgesMotionMatchingDebugger : AgesWindow
    {
        protected override string SystemName => "motion";
        protected override string SystemPackage => "com.twest.ages.motion";
        protected override string DocsUrl => "Packages/com.twest.ages.motion/README.md";
        protected override int RefreshMs => 100;

        const int MaxCandidates = 32;

        readonly List<AgesMmCandidate> _candidates = new List<AgesMmCandidate>();
        readonly Dictionary<ulong, string> _clipNames = new Dictionary<ulong, string>();
        AgesMotionMatcher _target;
        MultiColumnListView _list;
        StatsPanel _stats;
        PlotView _plot;
        bool _pinned, _drawTrajectory = true;

        [MenuItem("Window/AGES/Animation/Motion Matching Debugger", priority = 2202)]
        [AgesTool("com.twest.ages.motion", "Motion Matching Debugger", Description = "Candidates, costs and trajectory.", Order = 52)]
        public static void Open() => GetWindow<AgesMotionMatchingDebugger>("Motion Matching");

        void OnEnable() => SceneView.duringSceneGui += DrawScene;

        void OnDisable() => SceneView.duringSceneGui -= DrawScene;

        protected override void BuildContent(VisualElement content)
        {
            var pin = new ToolbarToggle { text = "Pin", tooltip = "Keep this character when the Hierarchy selection changes." };
            pin.RegisterValueChangedCallback(e => _pinned = e.newValue);
            Toolbar.Add(pin);
            var draw = new ToolbarToggle { text = "Trajectory", tooltip = "Draw the searched trajectory in the Scene view.", value = _drawTrajectory };
            draw.RegisterValueChangedCallback(e => _drawTrajectory = e.newValue);
            Toolbar.Add(draw);

            _stats = new StatsPanel();
            content.Add(_stats);
            _plot = new PlotView();
            _plot.style.height = 90;
            _plot.AddSeries("cost");
            content.Add(_plot);

            var columns = new Columns
            {
                Column("clip", "Candidate", 220, i => ClipName(_candidates[i].clip) +
                    ((_candidates[i].flags & AgesMotionH.AGES_MM_RESULT_MIRRORED) != 0 ? " (mirrored)" : "")),
                Column("time", "Time", 60, i => _candidates[i].time.ToString("F2")),
                Column("cost", "Cost", 70, i => _candidates[i].cost.ToString("F3")),
                Column("channels", "Cost per channel", 420, Channels),
            };
            _list = new MultiColumnListView(columns) { itemsSource = _candidates, fixedItemHeight = 18 };
            _list.style.flexGrow = 1;
            content.Add(_list);
        }

        static Column Column(string id, string title, float width, System.Func<int, string> text) => new Column
        {
            name = id, title = title, width = width,
            makeCell = () => new Label(),
            bindCell = (e, i) => ((Label)e).text = text(i),
        };

        string Channels(int row)
        {
            var candidate = _candidates[row];
            var text = new System.Text.StringBuilder();
            var channels = _target != null && _target.databases.Count > 0 && _target.databases[0] != null && _target.databases[0].schema != null
                ? _target.databases[0].schema.channels : null;
            int n = Mathf.Min((int)AgesMotionH.AGES_MM_DEBUG_CHANNELS, channels?.Count ?? 0);
            for (int i = 0; i < n; i++) text.Append(channels[i].kind).Append(' ').Append(candidate.channel_cost[i].ToString("F3")).Append("   ");
            return text.ToString();
        }

        string ClipName(ulong id) => _clipNames.TryGetValue(id, out var n) ? n : id.ToString("x16");

        void Follow()
        {
            if (!_pinned && Selection.activeGameObject != null && Selection.activeGameObject.TryGetComponent(out AgesMotionMatcher picked))
                _target = picked;
            if (_target == null && Application.isPlaying) _target = FindAnyObjectByType<AgesMotionMatcher>();
        }

        protected override void OnRefresh()
        {
            if (_list == null) return;
            Follow();
            _candidates.Clear();
            bool live = Application.isPlaying && _target != null && _target.IsRegistered;
            if (live)
            {
                _clipNames.Clear();
                foreach (var database in _target.databases)
                    if (database != null)
                        foreach (var entry in database.entries)
                            if (entry.clip != null) _clipNames[entry.clip.Id] = entry.clip.name;
                var library = AgesMotionLibrary.Handle;
                var buffer = stackalloc AgesMmCandidate[MaxCandidates];
                uint count = 0;
                if (library.Api.mm_debug_candidates(library.Context, _target.Instance, buffer, MaxCandidates, &count) >= 0)
                    for (int i = 0; i < Mathf.Min((int)count, MaxCandidates); i++) _candidates.Add(buffer[i]);
                var r = _target.Result;
                _stats.Set("Character", _target.name);
                _stats.Set("Playing", $"{ClipName(r.clip)} at {r.time:F2} s");
                _stats.Set("Cost", r.cost.ToString("F3"));
                _stats.Set("Play rate", r.play_rate.ToString("F2"));
                _plot.Push(0, r.cost);
            }
            else
            {
                _stats.Set("Character", Application.isPlaying ? "Select a GameObject with a Motion Matcher" : "Enter Play mode");
                _stats.Set("Playing", "—");
                _stats.Set("Cost", "—");
                _stats.Set("Play rate", "—");
            }
            _list.RefreshItems();
        }

        void DrawScene(SceneView view)
        {
            if (!_drawTrajectory || !Application.isPlaying || _target == null) return;
            var samples = _target.Trajectory;
            for (int i = 0; i < samples.Count; i++)
            {
                var s = samples[i];
                var p = new Vector3(s.position.x, s.position.y, s.position.z);
                var facing = new Quaternion(s.facing.x, s.facing.y, s.facing.z, s.facing.w);
                Handles.color = s.time < 0 ? new Color(0.6f, 0.6f, 0.6f) : new Color(0.2f, 0.8f, 1f);
                if (i > 0)
                {
                    var q = samples[i - 1].position;
                    Handles.DrawLine(new Vector3(q.x, q.y, q.z), p, 2f);
                }
                Handles.DrawSolidDisc(p, Vector3.up, 0.025f);
                if (i % 3 == 0) Handles.DrawLine(p, p + facing * Vector3.forward * 0.2f);
            }
        }
    }
}
