// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor
{
    /// <summary>Live view of the players and recorders of the running game.</summary>
    [AgesCapture(900, 680)]
    public sealed class ReplayDebuggerWindow : AgesWindow, IHandleSource
    {
        protected override string SystemName => ReplaySystem.Name;
        protected override string SystemPackage => ReplayEditorCommon.Package;
        protected override string DocsUrl => ReplayEditorCommon.Docs;
        protected override int RefreshMs => 100;

        struct ObjectRow
        {
            public ulong key;
            public string cls, owner, channels;
            public ReplayProxy proxy;
        }

        readonly List<Object> _targets = new List<Object>();
        readonly List<ObjectRow> _objects = new List<ObjectRow>();
        readonly List<string> _events = new List<string>();
        Object _target;
        ReplayPlayer _hooked;
        HandlePicker _picker;
        StatsPanel _stats;
        TimelineStrip _timeline;
        PlotView _bytes, _seeks;
        int _bytesSeries, _seekSeries;
        MultiColumnListView _table;
        ListView _eventList;
        VisualElement _player;
        Label _empty;
        long _lastBytes;
        double _lastSample;
        readonly Stopwatch _seek = new Stopwatch();

        static GUIContent WindowTitle => new GUIContent("Replay Debugger", ReplayBrowserWindow.Icon("ReplayPlayer"));

        void OnEnable() => titleContent = WindowTitle;

        [MenuItem("Window/AGES/Replay/Replay Debugger", false, 3100)]
        [AgesTool(ReplayEditorCommon.Package, "Replay Debugger", Description = "Players and recorders in Play mode.", Order = 1)]
        public static ReplayDebuggerWindow Open()
        {
            var w = GetWindow<ReplayDebuggerWindow>();
            w.titleContent = WindowTitle;
            return w;
        }

        public new string Title => "replay player or recorder";

        public IEnumerable<HandleItem> Items()
        {
            _targets.Clear();
            _targets.AddRange(Object.FindObjectsByType<ReplayPlayer>());
            _targets.AddRange(Object.FindObjectsByType<ReplayRecorder>());
            for (int i = 0; i < _targets.Count; i++)
                yield return new HandleItem
                {
                    Id = (ulong)(i + 1),
                    Path = (_targets[i] is ReplayPlayer ? "Players/" : "Recorders/") + _targets[i].name,
                };
        }

        public bool TryFromGameObject(GameObject go, out ulong id)
        {
            var _ = Items().ToList();
            int i = _targets.FindIndex(t => ((Component)t).gameObject == go);
            id = (ulong)(i + 1);
            return i >= 0;
        }

        protected override void BuildContent(VisualElement content)
        {
            _picker = new HandlePicker("Target", this);
            _picker.Changed += id => SetTarget(id > 0 && id <= (ulong)_targets.Count ? _targets[(int)id - 1] : null);
            content.Add(_picker);
            _empty = new Label("Enter Play mode with a Replay Player or Replay Recorder in the scene.");
            _empty.AddToClassList("ages-muted");
            content.Add(_empty);

            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.style.flexGrow = 1;
            content.Add(scroll);
            _stats = new StatsPanel();
            scroll.Add(_stats);
            _player = new VisualElement();
            scroll.Add(_player);

            _timeline = new TimelineStrip();
            _timeline.TimeChanged += t =>
            {
                if (_target is ReplayPlayer p && p.HasSource) TimedSeek(p, t);
            };
            _player.Add(_timeline);

            var plots = new VisualElement();
            plots.AddToClassList("ages-row");
            _bytes = new PlotView { Unit = "KiB/s" };
            _bytes.style.flexGrow = 1;
            _bytesSeries = _bytes.AddSeries("Read");
            _seeks = new PlotView { Unit = "ms" };
            _seeks.style.flexGrow = 1;
            _seekSeries = _seeks.AddSeries("Seek");
            plots.Add(_bytes);
            plots.Add(_seeks);
            _player.Add(plots);

            var objects = new AgesSection("Objects", "replay-debugger-objects");
            _table = new MultiColumnListView { itemsSource = _objects, fixedItemHeight = 18, selectionType = SelectionType.Single };
            Column("Key", 150, r => r.key.ToString("x"));
            Column("Class", 180, r => r.cls);
            Column("Owner", 60, r => r.owner);
            Column("Position", 220, r => r.channels);
            _table.selectionChanged += _ =>
            {
                if (_table.selectedItem is ObjectRow row && row.proxy != null) Selection.activeGameObject = row.proxy.gameObject;
            };
            _table.style.height = 200;
            objects.Add(_table);
            _player.Add(objects);

            var events = new AgesSection("Events", "replay-debugger-events");
            _eventList = new ListView(_events, 16, () => new Label(), (v, i) => ((Label)v).text = _events[i]);
            _eventList.style.height = 100;
            events.Add(_eventList);
            _player.Add(events);

            var log = new AgesSection("Native log", "replay-debugger-log", false);
            var view = new LogView(ReplaySystem.Name);
            view.style.height = 160;
            log.Add(view);
            scroll.Add(log);
        }

        void Column(string title, float width, Func<ObjectRow, string> text)
        {
            _table.columns.Add(new Column
            {
                title = title,
                width = width,
                makeCell = () => new Label(),
                bindCell = (v, i) =>
                {
                    if (i >= 0 && i < _objects.Count) ((Label)v).text = text(_objects[i]);
                },
            });
        }

        void SetTarget(Object target)
        {
            _target = target;
            Hook(target as ReplayPlayer);
            _events.Clear();
            _bytes.ClearData();
            _seeks.ClearData();
            _lastBytes = 0;
            _stats.ClearRows();
            Refresh();
        }

        void Hook(ReplayPlayer player)
        {
            if (_hooked == player) return;
            if (_hooked != null)
            {
                _hooked.ReplayEvent -= OnEvent;
                _hooked.StateChanged -= OnState;
            }
            _hooked = player;
            if (player != null)
            {
                player.ReplayEvent += OnEvent;
                player.StateChanged += OnState;
            }
        }

        void OnDisable() => Hook(null);

        void OnEvent(ReplayEventData e)
        {
            _events.Add($"{e.Time:0.00}  {e.Name ?? e.NameId.ToString("x8")}  key {e.Key:x}  {e.Data.Length} B{(e.FastForward ? "  (skipped over)" : "")}");
            if (_events.Count > 200) _events.RemoveAt(0);
            _eventList?.RefreshItems();
        }

        void OnState(ReplayPlaybackState state)
        {
            if (state == ReplayPlaybackState.Seeking && !_seek.IsRunning) _seek.Restart();
            else if (state != ReplayPlaybackState.Seeking && _seek.IsRunning)
            {
                _seek.Stop();
                _seeks?.Push(_seekSeries, (float)_seek.Elapsed.TotalMilliseconds);
            }
        }

        void TimedSeek(ReplayPlayer player, double time)
        {
            var watch = Stopwatch.StartNew();
            player.Seek(time);
            if (!player.IsBusy) _seeks.Push(_seekSeries, (float)watch.Elapsed.TotalMilliseconds);
        }

        protected override void OnRefresh()
        {
            if (_picker == null) return;
            if (_target == null)
            {
                var first = Application.isPlaying ? Items().FirstOrDefault() : default;
                if (first.Id != 0) _picker.SetValue(first.Id, first.Path);
            }
            _empty.style.display = _target == null ? DisplayStyle.Flex : DisplayStyle.None;
            _stats.style.display = _target == null ? DisplayStyle.None : DisplayStyle.Flex;
            _player.style.display = _target is ReplayPlayer ? DisplayStyle.Flex : DisplayStyle.None;

            if (_target is ReplayRecorder r) ShowRecorder(r);
            else if (_target is ReplayPlayer p) ShowPlayer(p);
        }

        void ShowRecorder(ReplayRecorder r)
        {
            _stats.Set("State", r.IsRecording ? "recording" : "stopped", r.IsRecording ? AgesStatus.Ok : AgesStatus.Off);
            if (!r.IsRecording) return;
            var s = r.Native.Stats();
            _stats.Set("Elapsed", ReplayEditorCommon.Clock(r.Time));
            _stats.Set("Frames", $"{r.FramesRecorded} ({r.FramesRefused} refused)",
                r.FramesRefused > 0 ? AgesStatus.Warn : (AgesStatus?)null);
            _stats.Set("Size", ReplayEditorCommon.Bytes(s.file_bytes));
            _stats.Set("Memory", ReplayEditorCommon.Bytes(s.memory_bytes));
            _stats.Set("Objects", $"{s.live_objects} live, {s.class_count} classes");
            _stats.Set("Keyframes", s.keyframe_count.ToString());
            _stats.Set("Writer queue", r.FileWriter != null ? r.FileWriter.QueuedOps + " ops" : "memory only");
        }

        void ShowPlayer(ReplayPlayer p)
        {
            _stats.Set("State", p.State.ToString(),
                p.State == ReplayPlaybackState.Failed ? AgesStatus.Error : p.IsBusy ? AgesStatus.Busy : AgesStatus.Ok);
            _stats.Set("Source", p.SourceName ?? "");
            _stats.Set("Speed", $"{p.Speed:0.##}×");
            _stats.Set("Time", $"{ReplayEditorCommon.Clock(p.Time - p.StartTime)} / {ReplayEditorCommon.Clock(p.Duration)}" +
                                   (p.Tick != uint.MaxValue ? $" (tick {p.Tick})" : ""));
            _stats.Set("Buffered until", ReplayEditorCommon.Clock(p.BufferedUntil - p.StartTime));
            _stats.Set("Pending", p.IsBusy ? "yes" : "no");
            if (!p.HasSource) return;

            _timeline.SetRange(p.StartTime, p.StartTime + Math.Max(0.001, p.Duration));
            _timeline.SetKeys(p.KeyframeTimes);
            _timeline.SetMarkers(p.Markers.Select(m => new TimelineStrip.Marker { Time = m.Start, Label = m.Name }));
            _timeline.Time = p.Time;

            double now = EditorApplication.timeSinceStartup;
            if (now - _lastSample >= 0.5)
            {
                _bytes.Push(_bytesSeries, (float)((p.BytesRead - _lastBytes) / 1024.0 / Math.Max(1e-3, now - _lastSample)));
                _lastBytes = p.BytesRead;
                _lastSample = now;
            }

            _objects.Clear();
            foreach (var proxy in p.Proxies.OrderBy(x => x.Key).Take(1000))
                _objects.Add(new ObjectRow
                {
                    key = proxy.Key,
                    cls = proxy.ClassName,
                    owner = proxy.Owner.ToString(),
                    proxy = proxy,
                    channels = proxy.transform.position.ToString("F2"),
                });
            _table.RefreshItems();
        }
    }
}
