// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Every shared control, live: the reference for system tracks, laid out like a
    /// system debugger (target picker, state, timeline, plot, stats, issues, log).
    /// </summary>
    [AgesCapture(1000, 780, Name = "controls-gallery")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class ControlsGalleryWindow : AgesWindow
    {
        sealed class DemoHandles : IHandleSource
        {
            public string Title => "demo agent";
            public IEnumerable<HandleItem> Items() =>
                Enumerable.Range(1, 12).Select(i => new HandleItem { Id = (ulong)i, Path = $"Village world/Agent {i}" });
            public bool TryFromGameObject(GameObject go, out ulong id)
            {
                id = (ulong)Mathf.Abs(go.name.GetHashCode() % 12) + 1;
                return true;
            }
        }

        static readonly TagInfo[] s_DemoTags =
        {
            new TagInfo { Name = "Status" }, new TagInfo { Name = "Status.Stun" }, new TagInfo { Name = "Status.Burning" },
            new TagInfo { Name = "Ability" }, new TagInfo { Name = "Ability.Action" }, new TagInfo { Name = "Ability.Action.Fireball" },
            new TagInfo { Name = "Cue" }, new TagInfo { Name = "Cue.Hit" },
        };

        protected override string SystemName => "hsm";
        protected override string SystemPackage => "com.twest.ages.hsm";
        protected override string DocsUrl => $"Packages/{AgesStyles.PackageName}/Documentation~/controls.md";
        protected override int RefreshMs => 100;

        TimelineStrip _timeline;
        PlotView _plot;
        StatsPanel _stats;
        StatusChip[] _states;
        CookStatusView _cook;
        double _t;
        int _frame;

        [MenuItem("Window/AGES/Editor Kit/Controls Gallery", false, 1000)]
        [AgesTool(AgesStyles.PackageName, "Controls Gallery", Description = "Every shared AGES control, live", Order = 10)]
        public static ControlsGalleryWindow Open()
        {
            var w = GetWindow<ControlsGalleryWindow>();
            w.minSize = new Vector2(640, 480);
            return w;
        }

        void OnEnable() => titleContent = new GUIContent("AGES Controls");

        protected override void BuildContent(VisualElement content)
        {
            var playPause = new Button { text = "Pause" };
            playPause.clicked += () => playPause.text = playPause.text == "Pause" ? "Play" : "Pause";
            Toolbar.Add(playPause);
            AddSearch(Toolbar, _ => { }).style.marginLeft = StyleKeyword.Auto;

            var split = new TwoPaneSplitView(0, 330, TwoPaneSplitViewOrientation.Horizontal);
            split.AddToClassList("ages-grow");
            content.Add(split);

            // Left pane: target, state, authoring controls.
            var left = new ScrollView(ScrollViewMode.Vertical) { horizontalScrollerVisibility = ScrollerVisibility.Hidden };
            var target = new AgesCard("Target");
            target.Add(new HandlePicker("Agent", new DemoHandles()));
            left.Add(target);

            var state = new AgesCard("State");
            var chips = new VisualElement();
            chips.AddToClassList("ages-row");
            chips.AddToClassList("ages-wrap");
            _states = new[]
            {
                new StatusChip(AgesStatus.Ok, "Patrol"), new StatusChip(AgesStatus.Busy, "Seeking slot"),
                new StatusChip(AgesStatus.Warn, "Slot claimed late"), new StatusChip(AgesStatus.Error, "Path failed"),
                new StatusChip(AgesStatus.Off, "Sleep"),
            };
            foreach (var c in _states) chips.Add(c);
            state.Add(chips);
            left.Add(state);

            var authoring = new AgesSection("Authoring fields", "gallery-authoring");
            var single = new TagField("Required tag", false, null, () => s_DemoTags);
            single.SetValueWithoutNotify("Status.Stun");
            authoring.Add(single);
            var multi = new TagField("Blocks abilities", true, null, () => s_DemoTags);
            multi.SetValuesWithoutNotify(new[] { "Ability.Action", "Status.Frozen" });
            authoring.Add(multi);
            _cook = new CookStatusView(() => _cook.Set(18_432, 0x9e3779b97f4a7c15, DateTime.UtcNow, false, null));
            _cook.Set(18_432, 0x9e3779b97f4a7c15, DateTime.UtcNow.AddMinutes(-12), true, null);
            authoring.Add(_cook);
            left.Add(authoring);

            var lib = new AgesSection("Native library", "gallery-lib");
            lib.Add(new NativeLibraryStatus("hsm", "com.twest.ages.hsm"));
            left.Add(lib);
            split.Add(left);

            // Right pane: timeline, plot, stats, log.
            var right = new VisualElement();
            right.style.paddingLeft = 6;
            var tl = new AgesCard("Timeline");
            _timeline = new TimelineStrip();
            _timeline.SetRange(0, 30);
            _timeline.SetKeys(Enumerable.Range(0, 7).Select(i => i * 5.0));
            _timeline.SetMarkers(new[]
            {
                new TimelineStrip.Marker { Time = 4.2, Label = "Fireball", Color = 0 },
                new TimelineStrip.Marker { Time = 11.5, Label = "Stun", Color = 2 },
                new TimelineStrip.Marker { Time = 22, Label = "Kill", Color = 1 },
            });
            _timeline.SetRanges(new[] { new TimelineStrip.Range { Start = 11.5, End = 14.5, Label = "Stunned" } });
            _timeline.TimeChanged += t => _t = t;
            tl.Add(_timeline);
            right.Add(tl);

            var plot = new AgesCard("Timings");
            _plot = new PlotView { Unit = " ms", MinY = 0 };
            _plot.style.height = 130;
            _plot.AddSeries("tick job");
            _plot.AddSeries("main thread");
            _plot.AddSeries("hot-swap stall");
            plot.Add(_plot);
            right.Add(plot);

            var stats = new AgesCard("Stats");
            _stats = new StatsPanel();
            stats.Add(_stats);
            right.Add(stats);

            var log = new AgesCard("Native log");
            var view = new LogView();
            view.style.height = 150;
            log.Add(view);
            right.Add(log);
            split.Add(right);

            Issues.Set(new[]
            {
                AgesIssue.Error("Slot 'Bench/Seat 2' has no tags, so no query can find it. Give it at least one tag.").WithFix("Add 'Seat'", () => { }),
                AgesIssue.Warning("Tag 'Status.Frozen' is not in any tag registry.").WithFix("Add to registry", () => { }),
                AgesIssue.Info("3 agents share one state machine asset; edits apply to all of them."),
            });
            Prefill();
        }

        void Prefill()
        {
            for (int i = 0; i < 240; i++) Step(i);
            if (AgesLogBuffer.Entries.Count == 0)
            {
                AgesLogBuffer.Add("hsm", "registered asset 0x51f2 (StateMachine 'Villager', 14 states)", LogType.Log);
                AgesLogBuffer.Add("sobj", "world 1 created: 64 objects, 210 slots", LogType.Log);
                AgesLogBuffer.Add("hsm", "swap gen 2 -> 3: state 18.4 KiB, schema 3 -> 3, 2.9 ms", LogType.Log);
                AgesLogBuffer.Add("sobj", "slot 41 claimed by a destroyed agent; released", LogType.Warning);
                AgesLogBuffer.Add("ages", "ages_loader_open(pcg): AGES_ERR_NOT_FOUND", LogType.Error);
            }
        }

        void Step(int frame)
        {
            float x = frame * 0.05f;
            _plot.Push(0, 0.35f + 0.12f * Mathf.Sin(x) + 0.05f * Mathf.PerlinNoise(x, 0.3f));
            _plot.Push(1, 0.12f + 0.04f * Mathf.Sin(x * 1.7f + 1) + 0.03f * Mathf.PerlinNoise(x, 2.1f));
            _plot.Push(2, frame % 80 == 40 ? 2.9f : 0f);
        }

        protected override void OnRefresh()
        {
            if (_plot == null) return;
            _frame++;
            Step(240 + _frame);
            _t = (_t + 0.1) % 30;
            _timeline.Time = _t;
            _stats.Set("Instances", "1,024");
            _stats.Set("Active states", $"{3000 + (_frame * 7) % 40:N0}");
            _stats.Set("Tick (jobs)", $"{0.35 + 0.12 * Math.Sin(_frame * 0.05):F2} ms");
            _stats.Set("Transitions / frame", $"{(_frame * 13) % 17}");
            _stats.Set("Events dropped", "0", AgesStatus.Ok);
            _stats.Set("Generation", "3");
        }
    }
}
