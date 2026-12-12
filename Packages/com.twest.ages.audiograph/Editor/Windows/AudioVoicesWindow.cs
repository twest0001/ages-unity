// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>Playing voices, the audio thread's load and underruns, and the hot swap button.</summary>
    [AgesCapture(900, 560, Name = "audiograph-voices")]
    public sealed class AudioVoicesWindow : AgesWindow
    {
        protected override string SystemName => AudioGraphSystem.Name;
        protected override string SystemPackage => "com.twest.ages.audiograph";
        protected override string DocsUrl => "Packages/com.twest.ages.audiograph/Documentation~/index.md";
        protected override int RefreshMs => 100;

        readonly List<AgesVoice> _voices = new List<AgesVoice>();
        MultiColumnListView _list;
        StatsPanel _stats;
        PlotView _load, _peak;
        Label _empty;
        int _loadSeries, _peakSeries;
        ulong _lastNs, _lastCallbacks;
        string _filter = "";

        [AgesTool("com.twest.ages.audiograph", "Audio Voices", Description = "Playing audio graph voices and audio load")]
        [MenuItem("Window/AGES/Audio Graph/Voices")]
        public static void Open() => GetWindow<AudioVoicesWindow>();

        void OnEnable() => titleContent = new GUIContent("Audio Voices",
            AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.audiograph/Editor/Icons/AudioGraph.png"));

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, text =>
            {
                _filter = text;
                Refresh();
            });
            Toolbar.Add(new Button(() => HotSwap.Request(AudioGraphSystem.Name))
                { text = "Hot Swap", tooltip = "Reload the audio library without stopping the voices" });
            Toolbar.Add(new Button(() => AudioShim.ages_ag_shim_stats_reset())
                { text = "Reset Counters" });

            _stats = new StatsPanel();
            _stats.style.flexShrink = 0;
            content.Add(_stats);

            var plots = new VisualElement();
            plots.AddToClassList("ages-row");
            plots.style.flexShrink = 0;
            _load = new PlotView { Unit = "%", MinY = 0 };
            _load.AddToClassList("ages-grow");
            _loadSeries = _load.AddSeries("Audio thread load");
            _peak = new PlotView { MinY = 0, MaxY = 1 };
            _peak.AddToClassList("ages-grow");
            _peakSeries = _peak.AddSeries("Loudest voice peak");
            plots.Add(_load);
            plots.Add(_peak);
            content.Add(plots);

            _empty = new Label("No voices. Enter Play mode and play an Audio Graph Source.");
            _empty.AddToClassList("ages-muted");
            content.Add(_empty);

            _list = new MultiColumnListView { itemsSource = _voices, fixedItemHeight = 20, selectionType = SelectionType.Single };
            _list.AddToClassList("ages-grow");
            _list.style.flexBasis = 0; // the rows scroll; they must not push the readouts away
            _list.style.minHeight = 0;
            AddColumn("Voice", 50, v => v.ShimId.ToString());
            AddColumn("Graph", 220, v => v.Graph != null ? v.Graph.name : "-");
            AddColumn("Output", 90, v => v.Bus < 0 ? "source" : "bus " + v.Bus);
            AddColumn("State", 80, v => v.IsFinished ? "finished" : "playing");
            AddColumn("Played", 90, v => Seconds(v));
            AddColumn("Peak", 70, v => v.Peak.Max() > 0 ? v.Peak.Max().ToString("0.000") : "-");
            _list.selectionChanged += picked =>
            {
                var voice = picked.OfType<AgesVoice>().FirstOrDefault();
                if (voice != null) EditorGUIUtility.PingObject(voice.Graph);
            };
            content.Add(_list);
        }

        static string Seconds(AgesVoice voice)
        {
            var world = AgesAudioGraphWorld.Existing;
            return world != null && world.SampleRate > 0
                ? $"{(double)voice.FramesRendered / world.SampleRate:0.00} s"
                : "-";
        }

        void AddColumn(string title, float width, System.Func<AgesVoice, string> text) =>
            _list.columns.Add(new Column
            {
                title = title,
                width = width,
                makeCell = () => new Label(),
                bindCell = (cell, i) => ((Label)cell).text = i < _voices.Count ? text(_voices[i]) : "",
            });

        protected override void OnRefresh()
        {
            var world = AgesAudioGraphWorld.Existing;
            _voices.Clear();
            if (world != null && world.IsAttached)
                _voices.AddRange(world.Voices.Where(v => v.IsAlive && (string.IsNullOrEmpty(_filter) ||
                    (v.Graph != null && v.Graph.name.IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) >= 0)))
                    .OrderBy(v => v.ShimId));
            _empty.style.display = _voices.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            _list.style.display = _voices.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _list.RefreshItems();

            if (world == null || !world.IsAttached)
            {
                _stats.Set("Audio thread", "idle");
                return;
            }
            var stats = AudioShim.Stats();
            _stats.Set("Voices", stats.voices.ToString());
            _stats.Set("Underruns", stats.underruns.ToString(), stats.underruns == 0 ? AgesStatus.Ok : AgesStatus.Error);
            _stats.Set("Render errors", stats.render_errors.ToString(),
                stats.render_errors == 0 ? AgesStatus.Ok : AgesStatus.Error);
            _stats.Set("Slowest callback", (stats.render_ns_max / 1e6).ToString("0.00") + " ms");
            _stats.Set("Last swap gap", world.LastSwapUnderrunMs.ToString("0.0") + " ms");

            // Load: time spent rendering since the last refresh against the audio time those callbacks covered.
            ulong callbacks = stats.callbacks - _lastCallbacks, ns = stats.render_ns_total - _lastNs;
            _lastCallbacks = stats.callbacks;
            _lastNs = stats.render_ns_total;
            if (callbacks > 0 && callbacks < 10000 && world.SampleRate > 0)
                _load.Push(_loadSeries, (float)(ns / (callbacks * (world.DspFrames * 1e9 / world.SampleRate)) * 100));
            _peak.Push(_peakSeries, _voices.Count == 0 ? 0 : _voices.Max(v => v.Peak.Max()));
        }
    }
}
