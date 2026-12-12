// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ephem.Editor
{
    /// <summary>Live numbers of one world: time scales, every body and the modifier weights.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [AgesCapture(560, 760)]
    public sealed class DayCycleDebuggerWindow : AgesWindow
    {
        protected override string SystemName => EphemSystem.Name;
        protected override string SystemPackage => EphemSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.ephem/Documentation~/index.md";
        protected override int RefreshMs => 250;

        // In AGES_EPHEM_BODY_* order.
        static readonly string[] BodyNames =
            { "Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune" };

        [SerializeField] AgesEphemWorld _world;

        ObjectField _worldField;
        StatsPanel _time, _bodies, _modifiers;
        string _modifierKey;

        [MenuItem("Window/AGES/Ephem/Day Cycle Debugger")]
        [AgesTool(EphemSystem.Package, "Day Cycle Debugger", Description = "Julian date, bodies and modifier weights")]
        public static DayCycleDebuggerWindow Open()
        {
            var w = GetWindow<DayCycleDebuggerWindow>();
            w.titleContent = new GUIContent("Day Cycle Debugger");
            w.minSize = new Vector2(420, 420);
            return w;
        }

        protected override void BuildContent(VisualElement content)
        {
            _modifierKey = null;
            var scroll = new ScrollView();
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            _worldField = new ObjectField("World") { objectType = typeof(AgesEphemWorld), value = _world };
            _worldField.RegisterValueChangedCallback(e =>
            {
                _world = e.newValue as AgesEphemWorld;
                Refresh();
            });
            scroll.Add(_worldField);

            _time = new StatsPanel();
            _bodies = new StatsPanel();
            _modifiers = new StatsPanel();
            scroll.Add(new Label("Time"));
            scroll.Add(_time);
            scroll.Add(new Label("Bodies (elevation, azimuth, distance, magnitude)"));
            scroll.Add(_bodies);
            scroll.Add(new Label("Modifier weights"));
            scroll.Add(_modifiers);
        }

        protected override void OnRefresh()
        {
            if (_time == null) return;
            if (_world == null) _world = AgesEphemWorld.Main;
            _worldField.SetValueWithoutNotify(_world);
            if (_world == null || !_world.IsReady)
            {
                _time.Set("state", EphemSystem.Error ?? "no ready world");
                return;
            }

            var f = _world.Frame;
            _time.Set("state", Application.isPlaying ? "playing" : "preview");
            _time.Set("clock hours", $"{f.time_hours:F4}");
            _time.Set("apparent hours", $"{f.apparent_time_hours:F4}");
            _time.Set("daylight saving", f.is_dst != 0 ? "yes" : "no");
            _time.Set("Julian date UTC", $"{f.julian_date_utc:F6}");
            _time.Set("Julian date TT", $"{f.julian_date_tt:F6}");
            _time.Set("GMST", $"{f.gmst_rad * Mathf.Rad2Deg:F4}°");
            _time.Set("GAST", $"{f.gast_rad * Mathf.Rad2Deg:F4}°");

            ShowBodies(f.julian_date_utc);
            ShowModifiers();
        }

        unsafe void ShowBodies(double julianDate)
        {
            var profile = _world.profile;
            if (profile == null || !EphemSystem.Handle.IsAttached) return;
            const int count = AgesEphemH.AGES_EPHEM_BODY_COUNT;
            var bodies = stackalloc int[count];
            var states = stackalloc AgesEphemBodyState[count];
            for (int i = 0; i < count; i++) bodies[i] = i;
            var observer = profile.ToObserver();
            var h = EphemSystem.Handle;
            if (h.Api.bodies_at(h.Context, julianDate, &observer, bodies, (uint)count, states) < 0) return;
            for (int i = 0; i < count; i++)
            {
                var s = states[i];
                _bodies.Set(BodyNames[i],
                    $"{s.elevation_refracted_rad * Mathf.Rad2Deg:F2}°   {s.azimuth_rad * Mathf.Rad2Deg:F2}°   " +
                    $"{s.distance_au:F4} au   {s.magnitude:F1}");
            }
        }

        void ShowModifiers()
        {
            var list = AgesDayModifier.All.Where(m => m.world == null || m.world == _world).ToList();
            string key = string.Join("|", list.Select(m => $"{m.name} #{m.Id}"));
            if (key != _modifierKey)
            {
                _modifierKey = key;
                _modifiers.ClearRows();
            }
            foreach (var m in list)
                _modifiers.Set($"{m.name} #{m.Id}", $"{_world.ModifierWeight(m):F3}   priority {m.priority}");
        }
    }
}
