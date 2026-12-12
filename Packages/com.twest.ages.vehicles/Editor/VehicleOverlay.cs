// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Scene view panel for the selected vehicle: mass and wheels, or live speed, gear and RPM.</summary>
    [Overlay(typeof(SceneView), "ages-vehicle", "AGES Vehicle")]
    sealed class VehicleOverlay : Overlay, ITransientOverlay
    {
        static AgesWheeledVehicle Selected =>
            Selection.activeGameObject != null ? Selection.activeGameObject.GetComponentInParent<AgesWheeledVehicle>() : null;

        public bool visible => Selected != null;

        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            VehicleUI.Style(root);
            root.AddToClassList("ages-vehicle-overlay");
            var title = new Label();
            title.style.unityFontStyleAndWeight = FontStyle.Bold;
            var line = new Label();
            root.Add(title);
            root.Add(line);
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(VehicleSetupWindow.Open) { text = "Setup" });
            buttons.Add(new Button(VehicleTelemetryWindow.Open) { text = "Telemetry" });
            root.Add(buttons);

            void Update()
            {
                var v = Selected;
                if (v == null) return;
                title.text = v.name;
                if (v.IsSimulating)
                    line.text = $"{v.SpeedKmh:F0} km/h · gear {WheeledVehicleEditor.Gear(v.CurrentGear)} · {v.EngineRpm:F0} rpm";
                else
                {
                    var body = v.GetComponent<Rigidbody>();
                    line.text = $"{(body != null ? body.mass : 0):F0} kg · {v.GetComponentsInChildren<AgesVehicleWheel>().Length} wheels";
                }
            }
            Update();
            root.schedule.Execute(Update).Every(100);
            return root;
        }
    }
}
