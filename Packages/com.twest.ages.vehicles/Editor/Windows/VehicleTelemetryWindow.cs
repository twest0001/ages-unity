// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Which vehicle the windows show: the selected one, else the last shown, else the first.</summary>
    static class VehicleSelection
    {
        public static AgesWheeledVehicle Pick(AgesWheeledVehicle current)
        {
            var selected = Selection.activeGameObject != null ? Selection.activeGameObject.GetComponentInParent<AgesWheeledVehicle>() : null;
            if (selected != null) return selected;
            if (current != null) return current;
            foreach (var world in AgesVehicleWorldHost.Live)
                if (world != null && world.Vehicles.Count > 0) return world.Vehicles[0];
            return Object.FindAnyObjectByType<AgesWheeledVehicle>();
        }
    }

    /// <summary>Live speed, engine, inputs and per-wheel state of the selected vehicle.</summary>
    [AgesCapture(900, 640)]
    public sealed class VehicleTelemetryWindow : AgesWindow
    {
        protected override string SystemName => VehicleSystem.Name;
        protected override string SystemPackage => VehicleSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.vehicles/Documentation~/index.md";
        protected override int RefreshMs => 50;

        AgesWheeledVehicle _vehicle;
        Label _name, _gear;
        Dial _speed, _rpm;
        Bar _throttle, _brake, _steer, _handbrake;
        PlotView _plot;
        int _speedSeries, _rpmSeries;
        Table _wheels;
        VisualElement _circles;
        readonly List<FrictionCircle> _circle = new List<FrictionCircle>();
        readonly List<string[]> _rows = new List<string[]>();

        [MenuItem("Window/AGES/Vehicles/Telemetry", priority = 2200)]
        [MenuItem("Tools/AGES/Vehicle Telemetry", priority = 2200)]
        [AgesTool(VehicleSystem.Package, "Vehicle Telemetry", Description = "Live speed, RPM and wheel state", Order = 1)]
        public static void Open() => GetWindow<VehicleTelemetryWindow>("Vehicle Telemetry").minSize = new Vector2(560, 420);

        protected override void BuildContent(VisualElement content)
        {
            VehicleUI.Style(content);
            _circle.Clear();
            var scroll = new ScrollView();
            content.Add(scroll);
            _name = new Label("No vehicle");
            scroll.Add(_name);

            var gauges = new VisualElement();
            gauges.AddToClassList("ages-row");
            _speed = new Dial("km/h");
            _rpm = new Dial("rpm");
            _gear = new Label("N");
            _gear.style.fontSize = 34;
            _gear.style.unityFontStyleAndWeight = FontStyle.Bold;
            _gear.style.alignSelf = Align.Center;
            gauges.Add(_speed);
            gauges.Add(_rpm);
            gauges.Add(_gear);
            scroll.Add(gauges);

            scroll.Add(_throttle = new Bar("Throttle"));
            scroll.Add(_brake = new Bar("Brake"));
            scroll.Add(_steer = new Bar("Steering", true));
            scroll.Add(_handbrake = new Bar("Handbrake"));

            _plot = new PlotView();
            _plot.style.height = 130;
            _speedSeries = _plot.AddSeries("km/h");
            _rpmSeries = _plot.AddSeries("rpm / 100");
            scroll.Add(_plot);

            _wheels = new Table("Wheel", "Contact", "Load N", "Susp.", "Slip °", "rad/s", "State");
            scroll.Add(_wheels);
            _circles = new VisualElement();
            _circles.AddToClassList("ages-row");
            _circles.style.flexWrap = Wrap.Wrap;
            scroll.Add(_circles);
        }

        protected override void OnRefresh()
        {
            _vehicle = VehicleSelection.Pick(_vehicle);
            if (_vehicle == null || _name == null)
            {
                if (_name != null) _name.text = "No vehicle in the open scenes.";
                return;
            }
            bool live = _vehicle.IsSimulating;
            _name.text = live ? _vehicle.name : $"{_vehicle.name}: enter Play mode for live values.";
            var t = _vehicle.Telemetry;
            var engine = _vehicle.setup != null ? _vehicle.setup.engine : null;
            float maxRpm = engine != null ? engine.maxRpm : 8000;
            _speed.Set(Mathf.Abs(t.forward_speed) * 3.6f, 240);
            _rpm.Set(t.engine_rpm, maxRpm, maxRpm * 0.9f);
            _gear.text = WheeledVehicleEditor.Gear(t.gear);
            _throttle.Set(t.throttle, $"{t.throttle:P0}");
            _brake.Set(t.brake, $"{t.brake:P0}");
            _steer.Set(t.steering, $"{t.steering:+0.00;-0.00;0}");
            _handbrake.Set(t.handbrake, $"{t.handbrake:P0}");
            if (live && EditorApplication.isPlaying && !EditorApplication.isPaused)
            {
                _plot.Push(_speedSeries, Mathf.Abs(t.forward_speed) * 3.6f);
                _plot.Push(_rpmSeries, t.engine_rpm / 100);
            }

            _rows.Clear();
            var wheels = _vehicle.Wheels;
            while (_circle.Count < wheels.Count)
            {
                var c = new FrictionCircle();
                _circle.Add(c);
                _circles.Add(c);
            }
            for (int i = 0; i < _circle.Count; i++)
                _circle[i].style.display = i < wheels.Count ? DisplayStyle.Flex : DisplayStyle.None;
            for (int i = 0; i < wheels.Count; i++)
            {
                var w = wheels[i];
                if (w == null) continue;
                _rows.Add(new[]
                {
                    w.name, w.IsGrounded ? "yes" : "no", $"{w.Load:F0}", $"{w.SuspensionLength:P0}",
                    $"{w.State.slip_angle:F1}", $"{w.AngularVelocity:F1}", w.IsSkidding ? "skid" : w.IsSlipping ? "slip" : "",
                });
                var root = _vehicle.transform;
                var heading = Quaternion.AngleAxis(w.SteeringAngle, root.up);
                float grip = Mathf.Max(1f, w.Load * (w.setup != null ? w.setup.frictionMultiplier : 2) * 0.7f);
                var force = w.ContactForce / grip;
                _circle[i].Set(new Vector2(Vector3.Dot(force, heading * root.right), Vector3.Dot(force, heading * root.forward)));
            }
            _wheels.Set(_rows);
        }
    }
}
