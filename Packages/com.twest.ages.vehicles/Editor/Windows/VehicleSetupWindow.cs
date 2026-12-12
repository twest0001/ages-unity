// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Wheel loads, ride frequencies, speed per gear and warnings of the selected vehicle.</summary>
    [AgesCapture(820, 620)]
    public sealed class VehicleSetupWindow : AgesWindow
    {
        protected override string SystemName => VehicleSystem.Name;
        protected override string SystemPackage => VehicleSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.vehicles/Documentation~/index.md";
        protected override int RefreshMs => 500;

        AgesWheeledVehicle _vehicle;
        Label _summary;
        Table _wheels;
        XYChart _torque, _gears;
        string _issueKey;

        [MenuItem("Window/AGES/Vehicles/Vehicle Setup", priority = 2201)]
        [AgesTool(VehicleSystem.Package, "Vehicle Setup", Description = "Loads, ride frequencies, gears and warnings", Order = 0)]
        public static void Open() => GetWindow<VehicleSetupWindow>("Vehicle Setup").minSize = new Vector2(520, 400);

        protected override void BuildContent(VisualElement content)
        {
            VehicleUI.Style(content);
            _issueKey = null;
            var scroll = new ScrollView();
            content.Add(scroll);
            _summary = new Label();
            _summary.AddToClassList("ages-wrap-text");
            scroll.Add(_summary);
            _wheels = new Table("Wheel", "Driven", "Load kg", "Ride Hz", "Sag cm", "Damper N·s/m");
            scroll.Add(_wheels);
            scroll.Add(_torque = new XYChart("rpm", "N·m"));
            scroll.Add(_gears = new XYChart("km/h", "rpm"));
        }

        protected override void OnRefresh()
        {
            _vehicle = VehicleSelection.Pick(_vehicle);
            if (_summary == null) return;
            if (_vehicle == null)
            {
                _summary.text = "Select a vehicle, or create one from GameObject > AGES > Vehicles.";
                _wheels.Set(new List<string[]>());
                Issues.Set(Enumerable.Empty<AgesIssue>());
                return;
            }
            var model = VehicleModel.Of(_vehicle);
            var com = model.CentreOfMass;
            _summary.text = $"{_vehicle.name}: {model.Mass:F0} kg, {model.Wheels.Count} wheels, centre of mass " +
                            $"({com.x:F2}, {com.y:F2}, {com.z:F2}) m";
            _wheels.Set(model.Wheels.Select(w => new[]
            {
                w.Component.name, w.Driven ? "yes" : "", $"{w.SprungMass:F0}", $"{w.Frequency:F2}",
                $"{w.Sag * 100:F1}", $"{w.DampingRate:F0}",
            }).ToList());

            var setup = _vehicle.setup;
            bool engine = setup != null && setup.engine != null;
            _torque.style.display = engine ? DisplayStyle.Flex : DisplayStyle.None;
            if (engine) VehicleCharts.Torque(_torque, setup.engine);
            bool gears = engine && setup.transmission != null;
            _gears.style.display = gears ? DisplayStyle.Flex : DisplayStyle.None;
            if (gears) VehicleCharts.Gears(_gears, setup.transmission, setup.engine, model.DrivenRadius);

            var issues = VehicleValidation.Vehicle(_vehicle).ToList();
            if (setup != null) issues.AddRange(VehicleValidation.Setup(setup));
            // Only rebuild the list when it changes, so fix buttons stay clickable.
            string key = string.Join("\n", issues.Select(i => i.Message));
            if (key == _issueKey) return;
            _issueKey = key;
            Issues.Set(issues);
        }
    }
}
