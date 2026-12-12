// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Storm.Editor
{
    /// <summary>The storm director's window: pick a storm type, scrub or play the storm in the editor, watch live values.</summary>
    [AgesCapture(980, 760)]
    public sealed class StormDirectorWindow : AgesWindow
    {
        protected override string Title => "Storm Director";
        protected override string DocsUrl => StormEditorKit.Docs;
        protected override int RefreshMs => 100;

        ObjectField _directorField;
        EnumField _typeField;
        IntegerField _seed;
        TimelineStrip _strip;
        PlotView _plot;
        StatsPanel _stats;
        Label _time;
        Button _play;
        DropdownField _speed;
        VisualElement _timelineHost;
        int _overviewKey = int.MinValue;
        bool _stripBusy;

        static readonly float[] Speeds = { 1f, 2f, 5f, 10f, 30f };

        public StormDirector Director => _directorField != null ? _directorField.value as StormDirector : null;

        [MenuItem("Window/AGES/Storm Director/Storm Director", false, 3200)]
        [AgesTool(StormEditorKit.Package, "Storm Director", Description = "Storm timeline, preview scrubbing and live weather values.")]
        public static StormDirectorWindow Open() => GetWindow<StormDirectorWindow>();

        public static StormDirectorWindow Open(StormDirector d)
        {
            var w = Open();
            w.SetDirector(d);
            return w;
        }

        void SetDirector(StormDirector d)
        {
            if (_directorField != null) _directorField.value = d;
        }

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            // Director and storm type.
            var top = new VisualElement();
            top.AddToClassList("ages-row");
            top.AddToClassList("ages-wrap");
            _directorField = new ObjectField("Director") { objectType = typeof(StormDirector), allowSceneObjects = true };
            _directorField.AddToClassList("ages-grow");
            _directorField.value = StormEditorKit.FindDirector();
            _directorField.RegisterValueChangedCallback(_ => { _overviewKey = int.MinValue; Refresh(); });
            top.Add(_directorField);
            top.Add(new Button(() => { var d = StormEditorKit.AddStorm(StormType.Thunderstorm); _directorField.value = d; }) { text = "Add storm to scene", tooltip = "Adds a Storm Director with a Thunderstorm timeline and the drivers that fit this scene (one Undo step)." });
            scroll.Add(top);

            var row2 = new VisualElement();
            row2.AddToClassList("ages-row");
            row2.AddToClassList("ages-wrap");
            _typeField = new EnumField("Storm type", StormType.Thunderstorm);
            _typeField.AddToClassList("ages-grow");
            _typeField.tooltip = "Replaces the timeline's phases with those of this storm type. Undoable.";
            _typeField.RegisterValueChangedCallback(e => ApplyType((StormType)e.newValue));
            row2.Add(_typeField);
            _seed = new IntegerField("Seed") { tooltip = "Seed of the gusts and lightning: the same seed gives the same storm." };
            _seed.RegisterValueChangedCallback(e =>
            {
                var tl = Director != null ? Director.timeline : null;
                if (tl == null || tl.seed == e.newValue) return;
                Undo.RecordObject(tl, "Change storm seed");
                tl.seed = e.newValue;
                EditorUtility.SetDirty(tl);
            });
            row2.Add(_seed);
            row2.Add(new Button(() => _seed.value = Random.Range(1, 99999)) { text = "Reroll", tooltip = "A new seed: different gust and lightning times." });
            scroll.Add(row2);

            // Transport.
            var transport = new VisualElement();
            transport.AddToClassList("ages-row");
            transport.AddToClassList("ages-wrap");
            _play = new Button(TogglePlay) { text = "Play" };
            _play.AddToClassList("ages-primary");
            transport.Add(_play);
            transport.Add(new Button(Rewind) { text = "Rewind" });
            transport.Add(new Button(() => { StormPreview.Stop(); }) { text = "End preview", tooltip = "Puts the clouds, wind, water and rain back as they were." });
            _speed = new DropdownField("Speed", Speeds.Select(s => s + "×").ToList(), 0) { tooltip = "Storm clock speed." };
            _speed.RegisterValueChangedCallback(_ => { if (Director != null) Director.timeScale = Speeds[Mathf.Max(0, _speed.index)]; });
            transport.Add(_speed);
            _time = new Label();
            _time.AddToClassList("ages-mono");
            _time.AddToClassList("ages-grow");
            transport.Add(_time);
            scroll.Add(transport);

            // Timeline.
            _strip = new TimelineStrip { Unit = "s" };
            _strip.style.height = 74;
            _strip.TimeChanged += OnScrub;
            _timelineHost = new VisualElement();
            _timelineHost.Add(_strip);
            scroll.Add(_timelineHost);

            _plot = new PlotView { MinY = 0f, MaxY = 1f, Unit = "" };
            _plot.style.height = 130;
            _plot.AddSeries("Wind", 120);
            _plot.AddSeries("Rain", 120);
            _plot.AddSeries("Clouds", 120);
            _plot.AddSeries("Lightning", 120);
            _plot.AddSeries("Flood", 120);
            var overview = new AgesSection("Storm overview (each line scaled 0 to 1)", "Ages.Storm.Overview");
            overview.Add(_plot);
            scroll.Add(overview);

            var live = new AgesSection("Live values", "Ages.Storm.Live");
            _stats = new StatsPanel();
            live.Add(_stats);
            scroll.Add(live);

            var phases = new AgesSection("Timeline asset", "Ages.Storm.Asset");
            phases.name = "timeline-host";
            scroll.Add(phases);
            _timelineEditorHost = phases;
        }

        AgesSection _timelineEditorHost;
        StormTimeline _shownAsset;

        void ApplyType(StormType type)
        {
            var d = Director;
            if (d == null || d.timeline == null || type == StormType.Custom) return;
            if (d.timeline.stormType == type) return;
            Undo.RecordObject(d.timeline, "Change storm type");
            StormPresets.Fill(d.timeline, type);
            EditorUtility.SetDirty(d.timeline);
            _overviewKey = int.MinValue;
            Refresh();
        }

        void TogglePlay()
        {
            var d = Director;
            if (d == null) return;
            if (d.IsPlaying) StormPreview.Pause(d); else StormPreview.Play(d);
        }

        void Rewind()
        {
            var d = Director;
            if (d == null) return;
            StormPreview.Scrub(d, 0f);
        }

        void OnScrub(double t)
        {
            if (_stripBusy) return;
            var d = Director;
            if (d == null) return;
            if (d.IsPlaying) StormPreview.Pause(d);
            StormPreview.Scrub(d, (float)t);
        }

        void RebuildOverview(StormDirector d)
        {
            var tl = d.timeline;
            float total = tl.TotalDuration;
            _stripBusy = true;
            _strip.SetRange(0, total);
            var ranges = new List<TimelineStrip.Range>();
            for (int i = 0; i < tl.phases.Count; i++)
                ranges.Add(new TimelineStrip.Range { Start = tl.PhaseStart(i), End = tl.PhaseStart(i) + tl.phases[i].durationSeconds, Label = tl.phases[i].name });
            _strip.SetRanges(ranges);
            var sched = d.Schedule;
            _strip.SetKeys(sched.Gusts.Select(g => (double)g.Start));
            var markers = new List<TimelineStrip.Marker>();
            for (int i = 0; i < tl.phases.Count; i++)
            {
                if (tl.phases[i].power == StormPowerEvent.Out) markers.Add(new TimelineStrip.Marker { Time = tl.PhaseStart(i), Label = "Power out", Color = 0 });
                if (tl.phases[i].power == StormPowerEvent.Restore) markers.Add(new TimelineStrip.Marker { Time = tl.PhaseStart(i), Label = "Power back", Color = 1 });
            }
            _strip.SetMarkers(markers);
            _stripBusy = false;

            const int n = 120;
            var wind = new float[n]; var rain = new float[n]; var cloud = new float[n]; var light = new float[n]; var flood = new float[n];
            float maxWind = 1f, maxLight = 1f, maxFlood = 0.5f;
            var vs = new StormValues[n];
            for (int i = 0; i < n; i++)
            {
                tl.ValuesAt(total * i / (n - 1), out vs[i]);
                maxWind = Mathf.Max(maxWind, vs[i].windSpeed); maxLight = Mathf.Max(maxLight, vs[i].lightningPerMinute); maxFlood = Mathf.Max(maxFlood, vs[i].waterLevelM);
            }
            for (int i = 0; i < n; i++)
            {
                wind[i] = vs[i].windSpeed / maxWind; rain[i] = vs[i].precipitation; cloud[i] = vs[i].cloudCoverage;
                light[i] = vs[i].lightningPerMinute / maxLight; flood[i] = Mathf.Max(0f, vs[i].waterLevelM) / maxFlood;
            }
            _plot.SetValues(0, wind); _plot.SetValues(1, rain); _plot.SetValues(2, cloud); _plot.SetValues(3, light); _plot.SetValues(4, flood);
            _seedShown = int.MinValue;
        }

        int _seedShown = int.MinValue;

        protected override void OnRefresh()
        {
            if (_directorField == null) return;
            var d = Director;
            if (d == null && !_directorField.focusController?.focusedElement?.Equals(_directorField) == true) { d = StormEditorKit.FindDirector(); if (d != null) _directorField.SetValueWithoutNotify(d); }
            var issues = new List<AgesIssue>();
            if (d == null)
            {
                issues.Add(AgesIssue.Info("No Storm Director in the open scene. Add one to preview a storm here.")
                    .WithFix("Add Thunderstorm to scene", () => { _directorField.value = StormEditorKit.AddStorm(StormType.Thunderstorm); }));
                _stats.ClearRows();
                _time.text = "";
                _play.SetEnabled(false);
                Issues.Set(issues);
                return;
            }
            _play.SetEnabled(d.timeline != null && d.timeline.phases.Count > 0);
            if (d.timeline == null)
            {
                issues.Add(AgesIssue.Error("The director has no timeline.", d).WithFix("Create Thunderstorm timeline", () =>
                { Undo.RecordObject(d, "Create storm timeline"); d.timeline = StormEditorKit.CreateTimelineAsset(StormType.Thunderstorm); EditorUtility.SetDirty(d); }));
                Issues.Set(issues);
                return;
            }
            int key = d.timeline.version * 31 + d.EffectiveSeed + d.timeline.phases.Count;
            if (key != _overviewKey) { _overviewKey = key; RebuildOverview(d); }
            if (_shownAsset != d.timeline)
            {
                _shownAsset = d.timeline;
                _timelineEditorHost.Clear();
                _timelineEditorHost.Add(new InspectorElement(d.timeline));
                _typeField.SetValueWithoutNotify(d.timeline.stormType);
            }
            if (_seedShown != d.timeline.seed) { _seedShown = d.timeline.seed; _seed.SetValueWithoutNotify(d.timeline.seed); }

            var s = d.State;
            _stripBusy = true;
            _strip.Time = s.Time;
            _stripBusy = false;
            _play.text = d.IsPlaying ? "Pause" : "Play";
            _time.text = $"{s.Time:0.0} s / {d.Duration:0} s" + (StormPreview.IsActive ? "   previewing" : "");
            var v = s.Values;
            var phase = d.timeline.phases[Mathf.Clamp(s.PhaseIndex, 0, d.timeline.phases.Count - 1)];
            _stats.Set("Phase", $"{phase.name}" + (s.BlendToNext > 0.01f ? $" → blending into {d.timeline.phases[s.NextPhaseIndex].name} {s.BlendToNext * 100f:0}%" : ""));
            _stats.Set("Wind", $"{v.windSpeed:0.0} m/s ({v.windSpeed * 3.6f:0} km/h) toward {v.windDirectionDeg:0}°");
            _stats.Set("Gust", s.GustEnvelope > 0.01f ? $"blowing, {s.GustEnvelope * 100f:0}%" : s.SecondsToNextGust >= 0f ? $"next in {s.SecondsToNextGust:0.0} s" : "none left", s.GustEnvelope > 0.01f ? AgesStatus.Warn : (AgesStatus?)null);
            _stats.Set("Precipitation", $"{s.Precipitation} at {v.precipitation * 100f:0}%");
            _stats.Set("Clouds", $"{v.cloudCoverage * 100f:0}% coverage, density × {v.cloudDensity:0.00}");
            _stats.Set("Lightning", $"{v.lightningPerMinute:0.0} per minute");
            _stats.Set("Flood", $"{v.waterLevelM:0.00} m above normal");
            _stats.Set("Seed", d.EffectiveSeed + $", {d.Schedule.Gusts.Count} gusts, {d.Schedule.Strikes.Count} strikes");
            Issues.Set(issues);
        }

        protected override string StatusText()
        {
            var d = Director;
            string mode = EditorApplication.isPlaying ? "Play mode" : "Edit mode";
            return d == null ? mode : $"{mode} · {(StormPreview.IsActive ? "previewing" : d.IsPlaying ? "playing" : "stopped")}";
        }

        void OnDisable() { }
    }
}
