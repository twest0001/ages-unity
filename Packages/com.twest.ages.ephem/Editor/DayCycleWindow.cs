// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ephem.Editor
{
    /// <summary>Time of day, place, date and the sun and moon over the day.</summary>
    [AgesCapture(560, 900)]
    public sealed class DayCycleWindow : AgesWindow
    {
        protected override string SystemName => EphemSystem.Name;
        protected override string SystemPackage => EphemSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.ephem/Documentation~/index.md";
        protected override int RefreshMs => 250;

        [SerializeField] AgesEphemWorld _world;

        ObjectField _worldField;
        TimelineStrip _timeline;
        PlotView _plot;
        Label _readout;
        VisualElement _profileBox;
        int _sunSeries, _moonSeries, _version;
        AgesDayProfile _shown, _plotted;
        string _issueKey;
        readonly DayPath _path = new DayPath();

        [MenuItem("Window/AGES/Ephem/Day Cycle")]
        [AgesTool(EphemSystem.Package, "Day Cycle", Description = "Time of day, place, date and sun path")]
        public static DayCycleWindow Open()
        {
            var w = GetWindow<DayCycleWindow>();
            w.titleContent = new GUIContent("Day Cycle");
            w.minSize = new Vector2(420, 480);
            return w;
        }

        protected override void BuildContent(VisualElement content)
        {
            _shown = null;
            _plotted = null;
            _issueKey = null;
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

            var city = new DropdownField("City preset", CityPreset.All.Select(c => c.Name).ToList(), -1);
            city.RegisterValueChangedCallback(_ =>
            {
                if (city.index < 0 || _world == null || _world.profile == null) return;
                CityPreset.All[city.index].Apply(_world.profile);
                ShowWorld();
            });
            scroll.Add(city);

            _timeline = new TimelineStrip { Unit = "h" };
            _timeline.SetRange(0, 24);
            _timeline.TimeChanged += Scrub;
            scroll.Add(_timeline);
            _readout = new Label();
            _readout.AddToClassList("ages-mono");
            scroll.Add(_readout);

            _plot = new PlotView { Unit = "°", MinY = -90, MaxY = 90 };
            _plot.style.minHeight = 180;
            _sunSeries = _plot.AddSeries("Sun elevation", DayPath.Count);
            _moonSeries = _plot.AddSeries("Moon elevation", DayPath.Count);
            scroll.Add(_plot);

            _profileBox = new VisualElement();
            scroll.Add(_profileBox);
        }

        void Scrub(double hour)
        {
            if (_world == null) return;
            if (Application.isPlaying)
            {
                _world.SetTime(hour);
            }
            else
            {
                Undo.RecordObject(_world, "Preview time");
                _world.previewHour = (float)hour;
                PrefabUtility.RecordPrefabInstancePropertyModifications(_world);
                ShowWorld();
            }
        }

        void ShowWorld()
        {
            if (_world == null) return;
            _world.Tick(0);
            SceneView.RepaintAll();
        }

        protected override void OnRefresh()
        {
            if (_timeline == null) return;
            if (_world == null) _world = AgesEphemWorld.Main;
            _worldField.SetValueWithoutNotify(_world);

            // Rebuild the issue list only when its text changes, so fix buttons stay clickable.
            var issues = EphemChecks.World(_world).ToList();
            string key = string.Join("|", issues.Select(i => i.Message));
            if (key != _issueKey)
            {
                _issueKey = key;
                Issues.Set(issues);
            }

            var profile = _world != null ? _world.profile : null;
            if (profile != _shown)
            {
                _shown = profile;
                _profileBox.Clear();
                if (profile != null) _profileBox.Add(new InspectorElement(profile));
            }
            if (profile == null) return;

            if (profile != _plotted || profile.Version != _version)
            {
                if (_path.Compute(profile))
                {
                    _plot.SetValues(_sunSeries, _path.SunElevation);
                    _plot.SetValues(_moonSeries, _path.MoonElevation);
                    if (EphemSystem.TrySunEvents(profile, profile.year, profile.month, profile.day, out var events))
                        _timeline.SetMarkers(new[]
                        {
                            Marker(events.sunrise_hours, "sunrise"), Marker(events.solar_noon_hours, "noon"),
                            Marker(events.sunset_hours, "sunset"),
                        });
                    _plotted = profile;
                    _version = profile.Version;
                    if (!Application.isPlaying) ShowWorld();
                }
            }

            if (!_world.IsReady) return;
            var f = _world.Frame;
            _timeline.Time = f.time_hours;
            int minutes = (int)(f.apparent_time_hours * 60);
            _readout.text = $"{minutes / 60:00}:{minutes % 60:00}{(f.is_dst != 0 ? " DST" : "")}   " +
                            $"sun el {f.sun.elevation_refracted_rad * Mathf.Rad2Deg:F1}° az {f.sun.azimuth_rad * Mathf.Rad2Deg:F1}°   " +
                            $"moon lit {f.moon.illuminated_fraction * 100:F0}%";
        }

        static TimelineStrip.Marker Marker(double hour, string label) =>
            new TimelineStrip.Marker { Time = hour, Label = label };
    }
}
