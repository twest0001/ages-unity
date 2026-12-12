// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Music.EditorTools
{
    /// <summary>Live state of every music player: position, section, voices, queue and the event log.</summary>
    [AgesCapture(1000, 640, Name = "music-debugger")]
    internal sealed class MusicDebuggerWindow : AgesWindow
    {
        protected override string SystemName => MusicSystem.Name;
        protected override string SystemPackage => MusicStyles.Package;
        protected override string DocsUrl => MusicStyles.Docs;
        protected override int RefreshMs => 100;

        readonly List<AgesMusicPlayer> _players = new List<AgesMusicPlayer>();
        readonly Dictionary<AgesMusicPlayer, Action<AgesMusEvent>> _handlers = new Dictionary<AgesMusicPlayer, Action<AgesMusEvent>>();
        readonly List<string> _lines = new List<string>();
        MultiColumnListView _table;
        ListView _log;
        StatsPanel _stats;
        PlotView _plot;
        Label _empty, _logEmpty;
        Toggle _beats, _notes;
        int _voicesSeries, _queueSeries, _selected = -1;
        string _filter = "";

        [AgesTool(MusicStyles.Package, "Music Debugger", Description = "Players, position, voices, queue and events", Order = 10)]
        public static MusicDebuggerWindow OpenTool() => GetWindow<MusicDebuggerWindow>();

        [MenuItem("Window/AGES/Music/Debugger", priority = 2100)]
        static void OpenMenu() => OpenTool();

        void OnEnable() => titleContent = new GUIContent("Music Debugger", MusicStyles.Icon("AgesMusicPlayer"));
        void OnDisable() => Unsubscribe(null);

        protected override void BuildContent(VisualElement content)
        {
            content.With();
            AddSearch(Toolbar, text => { _filter = text; Refresh(); });
            _beats = new Toggle("Beats") { value = true, tooltip = "Show beat events in the log" };
            _notes = new Toggle("Notes") { tooltip = "Show note events in the log" };
            Toolbar.Add(_beats);
            Toolbar.Add(_notes);
            Toolbar.Add(new Button(() => { _lines.Clear(); _log?.RefreshItems(); }) { text = "Clear log" });

            _empty = new Label("No music players. Enter Play mode with a scene that has one: GameObject > AGES > Music > Music Player.");
            _empty.AddToClassList("ages-muted");
            content.Add(_empty);

            _table = new MultiColumnListView { itemsSource = _players, fixedItemHeight = 20, selectionType = SelectionType.Single };
            _table.style.flexShrink = 0;
            _table.style.maxHeight = 150;
            Column("Player", 170, p => p.name);
            Column("Song", 150, p => p.Song != null ? p.Song.name : "-");
            Column("State", 70, p => State(p, out var s) ? Transport(s.transport) : "-");
            Column("Bar : beat", 80, p => State(p, out var s) ? $"{s.bar} : {(int)s.beat}" : "-");
            Column("Section", 60, p => State(p, out var s) ? (s.section < 0 ? "-" : s.section.ToString()) : "-");
            Column("Tempo", 70, p => State(p, out var s) ? $"{s.bpm * s.speed:0.#}" : "-");
            Column("Voices", 60, p => State(p, out var s) ? s.voices.ToString() : "-");
            Column("Queue", 70, p => State(p, out var s) ? $"{s.queue_used}/{s.queue_capacity}" : "-");
            Column("Lost", 50, p => p.LostEvents.ToString());
            _table.selectionChanged += picked =>
            {
                var p = picked.OfType<AgesMusicPlayer>().FirstOrDefault();
                _selected = p == null ? -1 : _players.IndexOf(p);
                if (p != null) Selection.activeObject = p;
            };
            content.Add(_table);

            var lower = new VisualElement();
            lower.AddToClassList("ages-row");
            lower.AddToClassList("ages-grow");
            lower.style.alignItems = Align.Stretch;
            lower.style.minHeight = 0;
            var left = new VisualElement();
            left.style.width = 300;
            left.style.flexShrink = 0;
            _stats = new StatsPanel();
            left.Add(_stats);
            _plot = new PlotView { MinY = 0 };
            _plot.style.height = 110;
            _voicesSeries = _plot.AddSeries("Voices");
            _queueSeries = _plot.AddSeries("Queued commands");
            left.Add(_plot);
            lower.Add(left);

            _log = new ListView { itemsSource = _lines, fixedItemHeight = 16, selectionType = SelectionType.None };
            _log.makeItem = () =>
            {
                var l = new Label();
                l.AddToClassList("ages-mono");
                return l;
            };
            _log.bindItem = (e, i) => ((Label)e).text = i < _lines.Count ? _lines[i] : "";
            _log.AddToClassList("ages-grow");
            _log.style.minHeight = 0;
            _logEmpty = new Label("No events yet. Events of every player appear here as they are raised.");
            _logEmpty.AddToClassList("ages-muted");
            _logEmpty.AddToClassList("ages-grow");
            lower.Add(_logEmpty);
            lower.Add(_log);
            content.Add(lower);
        }

        void Column(string title, float width, Func<AgesMusicPlayer, string> text) =>
            _table.columns.Add(new Column
            {
                title = title, width = width, makeCell = () => { var l = new Label(); l.AddToClassList("ages-mono"); return l; },
                bindCell = (cell, i) => ((Label)cell).text = i < _players.Count && _players[i] != null ? text(_players[i]) : "",
            });

        static bool State(AgesMusicPlayer p, out AgesMusPlayerState s)
        {
            s = default;
            return p != null && p.IsCreated && p.TryGetState(out s);
        }

        static string Transport(int t) => t == AgesMusicH.AGES_MUS_TRANSPORT_PLAYING ? "playing" : t == AgesMusicH.AGES_MUS_TRANSPORT_PAUSED ? "paused"
            : t == AgesMusicH.AGES_MUS_TRANSPORT_FINISHED ? "finished" : "stopped";

        protected override void OnRefresh()
        {
            var found = UnityEngine.Object.FindObjectsByType<AgesMusicPlayer>()
                .Where(p => string.IsNullOrEmpty(_filter) || p.name.IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0).ToList();
            Unsubscribe(found);
            _players.Clear();
            _players.AddRange(found);
            foreach (var p in found) Subscribe(p);
            _empty.style.display = _players.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            _table.style.display = _players.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _table.RefreshItems();

            var current = _selected >= 0 && _selected < _players.Count ? _players[_selected] : _players.FirstOrDefault();
            if (State(current, out var s))
            {
                _stats.Set("Position", $"bar {s.bar} · beat {s.beat:0.00}");
                _stats.Set("Tick", s.tick.ToString());
                _stats.Set("Transport", Transport(s.transport), s.transport == AgesMusicH.AGES_MUS_TRANSPORT_PLAYING ? AgesStatus.Ok : AgesStatus.Off);
                _stats.Set("Tempo", $"{s.bpm:0.#} BPM × {s.speed:0.##}");
                _stats.Set("Signature", $"{s.numerator}/{s.denominator}");
                _stats.Set("Voices", s.voices.ToString());
                _stats.Set("Queue", $"{s.queue_used} / {s.queue_capacity}", s.queue_used > s.queue_capacity * 0.8 ? AgesStatus.Warn : (AgesStatus?)null);
                _stats.Set("Frames rendered", s.frames_rendered.ToString("N0"));
                _stats.Set("Lost events", current.LostEvents.ToString(), current.LostEvents > 0 ? AgesStatus.Error : (AgesStatus?)null);
                _plot.Push(_voicesSeries, s.voices);
                _plot.Push(_queueSeries, s.queue_used);
            }
            else _stats.Set("Selected player", _players.Count == 0 ? "none" : "not created");
            _log.style.display = _lines.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _logEmpty.style.display = _lines.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            _log.RefreshItems();
        }

        protected override string StatusText() => base.StatusText() + $" · {_players.Count} players · {_lines.Count} log lines";

        void Subscribe(AgesMusicPlayer p)
        {
            if (_handlers.ContainsKey(p)) return;
            Action<AgesMusEvent> handler = e => OnEvent(p, e);
            _handlers.Add(p, handler);
            p.Received += handler;
        }

        void Unsubscribe(List<AgesMusicPlayer> keep)
        {
            foreach (var p in _handlers.Keys.ToList())
            {
                if (keep != null && keep.Contains(p)) continue;
                if (p != null) p.Received -= _handlers[p];
                _handlers.Remove(p);
            }
        }

        void OnEvent(AgesMusicPlayer p, AgesMusEvent e)
        {
            if (e.kind == AgesMusicH.AGES_MUS_EVENT_BEAT && !(_beats?.value ?? false)) return;
            if ((e.kind == AgesMusicH.AGES_MUS_EVENT_NOTE_ON || e.kind == AgesMusicH.AGES_MUS_EVENT_NOTE_OFF) && !(_notes?.value ?? false)) return;
            string text = e.kind switch
            {
                AgesMusicH.AGES_MUS_EVENT_BEAT => $"beat {e.index} of bar {e.bits}",
                AgesMusicH.AGES_MUS_EVENT_BAR => $"bar {e.bits}",
                AgesMusicH.AGES_MUS_EVENT_SECTION => $"section {e.index}",
                AgesMusicH.AGES_MUS_EVENT_CUE => $"cue {e.tag} (command {e.index}) took effect",
                AgesMusicH.AGES_MUS_EVENT_TEMPO => $"tempo {e.value:0.#} BPM",
                AgesMusicH.AGES_MUS_EVENT_SIGNATURE => $"signature {e.index}/{e.bits}",
                AgesMusicH.AGES_MUS_EVENT_TRANSPORT => $"transport {Transport((int)e.index)}",
                AgesMusicH.AGES_MUS_EVENT_NOTE_ON => $"note on track {e.index} note {e.bits} velocity {e.value:0}",
                AgesMusicH.AGES_MUS_EVENT_NOTE_OFF => $"note off track {e.index} note {e.bits}",
                AgesMusicH.AGES_MUS_EVENT_LOOP => "loop",
                AgesMusicH.AGES_MUS_EVENT_SEEK => $"seek to tick {e.bits}",
                AgesMusicH.AGES_MUS_EVENT_END => "end of song",
                AgesMusicH.AGES_MUS_EVENT_DROPPED => $"{e.bits} dropped",
                _ => $"event {e.kind}",
            };
            _lines.Add($"{Time.realtimeSinceStartup,8:0.00}  {p.name}  {text}");
            if (_lines.Count > 300) _lines.RemoveRange(0, 100);
        }
    }
}
