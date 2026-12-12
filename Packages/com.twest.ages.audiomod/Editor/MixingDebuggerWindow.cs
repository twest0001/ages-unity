// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.AudioMod.EditorTools
{
    /// <summary>Live bus and patch values of the active world, with mix buttons and the zone state.</summary>
    public sealed class MixingDebuggerWindow : AgesWindow
    {
        protected override string SystemName => AudioModSystem.Name;
        protected override string SystemPackage => "com.twest.ages.audiomod";
        protected override int RefreshMs => 100;

        sealed class Row
        {
            public ScriptableObject asset;
            public ProgressBar bar;
        }

        readonly List<Row> _rows = new List<Row>();
        VisualElement _list;
        StatsPanel _zones;
        AudioModWorld _shown;

        [AgesTool("com.twest.ages.audiomod", "Mixing Debugger", Description = "Bus values, mixes and audio zones")]
        [MenuItem("Window/AGES/Audio Modulation/Mixing Debugger")]
        public static void Open() => GetWindow<MixingDebuggerWindow>();

        void OnEnable() => titleContent = new GUIContent("Mixing Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _shown = null;
            _zones = new StatsPanel();
            content.Add(_zones);
            _list = new ScrollView();
            _list.style.flexGrow = 1;
            content.Add(_list);
        }

        void Rebuild(AudioModWorld world)
        {
            _list.Clear();
            _rows.Clear();
            _shown = world;
            if (world == null || world.bank == null)
            {
                _list.Add(new Label("Enter Play mode with an Audio Mod World that has a bank."));
                return;
            }
            var bank = world.bank;
            foreach (var mix in bank.mixes)
            {
                if (mix == null) continue;
                var m = mix;
                var line = new VisualElement();
                line.AddToClassList("ages-row");
                var label = new Label(m.name);
                label.AddToClassList("ages-grow");
                line.Add(label);
                line.Add(new Button(() => world.ActivateMix(m)) { text = "Activate" });
                line.Add(new Button(() => world.DeactivateMix(m)) { text = "Deactivate" });
                _list.Add(line);
            }
            var buses = new List<ScriptableObject>();
            foreach (var bus in bank.buses) if (bus != null) buses.Add(bus);
            foreach (var mix in bank.mixes)
                if (mix != null)
                    foreach (var stage in mix.stages)
                        if (stage.bus != null && !buses.Contains(stage.bus)) buses.Add(stage.bus);
            foreach (var patch in bank.patches) if (patch != null) buses.Add(patch);
            foreach (var asset in buses)
            {
                var bar = new ProgressBar { lowValue = 0f, highValue = 1f, title = asset.name };
                _list.Add(bar);
                _rows.Add(new Row { asset = asset, bar = bar });
            }
        }

        protected override void OnRefresh()
        {
            if (_list == null) return;
            var world = EditorApplication.isPlaying ? AudioModWorld.Active : null;
            if (world != _shown || (world == null && _list.childCount == 0)) Rebuild(world);
            if (world == null || !world.IsValid) return;
            foreach (var row in _rows)
            {
                if (!world.TryRead(row.asset, out var v)) continue;
                row.bar.value = v.normalized;
                row.bar.title = $"{row.asset.name}   {v.normalized:0.000}   ({v.unit:0.##})";
            }
            var s = world.ListenerState;
            _zones.Set("Zones at listener", s.inside_count.ToString());
            _zones.Set("Exterior volume / low-pass", $"{s.exterior_volume:0.00} / {s.exterior_lpf:0} Hz");
            _zones.Set("Interior volume / low-pass", $"{s.interior_volume:0.00} / {s.interior_lpf:0} Hz");
        }
    }
}
