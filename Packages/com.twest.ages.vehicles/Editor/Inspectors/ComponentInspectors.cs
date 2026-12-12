// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Vehicles.EditorTools
{
    [CustomEditor(typeof(AgesWheeledVehicle)), CanEditMultipleObjects]
    sealed class WheeledVehicleEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("setup"));
            Section(body, "Rigidbody", "body", true, "overrideCentreOfMass", "centreOfMass", "inertiaScale");
            Section(body, "Wheel traces", "traces", true, "traceMask");

            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(VehicleSetupWindow.Open) { text = "Vehicle Setup", tooltip = "Wheel loads, ride frequencies and warnings" });
            buttons.Add(new Button(VehicleTelemetryWindow.Open) { text = "Telemetry", tooltip = "Live speed, RPM and per-wheel state" });
            body.Add(buttons);

            if (targets.Length != 1) return;
            var live = new StatsPanel();
            body.Add(live);
            var vehicle = (AgesWheeledVehicle)target;
            live.schedule.Execute(() =>
            {
                live.style.display = vehicle != null && vehicle.IsSimulating ? DisplayStyle.Flex : DisplayStyle.None;
                if (vehicle == null || !vehicle.IsSimulating) return;
                live.Set("Speed", $"{vehicle.SpeedKmh:F0} km/h");
                live.Set("Gear", Gear(vehicle.CurrentGear));
                live.Set("Engine", $"{vehicle.EngineRpm:F0} rpm");
                live.Set("State", vehicle.IsAsleep ? "asleep" : vehicle.IsAirborne ? "airborne" : "driving");
            }).Every(100);
        }

        public static string Gear(int gear) => gear < 0 ? (gear == -1 ? "R" : "R" + -gear) : gear == 0 ? "N" : gear.ToString();

        protected override IEnumerable<AgesIssue> Validate(Object target) => VehicleValidation.Vehicle((AgesWheeledVehicle)target);
    }

    [CustomEditor(typeof(AgesVehicleWheel)), CanEditMultipleObjects]
    sealed class VehicleWheelEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body) => AddFields(body);

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var wheel = (AgesVehicleWheel)target;
            if (wheel.setup == null) yield return AgesIssue.Error($"{wheel.name} has no Wheel Setup.", wheel).WithFix("Create wheel setup", () => AgesFixes.Assign(wheel, "setup", AgesFixes.CreateAsset<WheelSetupAsset>("Vehicles")));
            else foreach (var i in VehicleValidation.WheelSetup(wheel.setup)) yield return i;
            if (wheel.GetComponentInParent<AgesWheeledVehicle>() == null)
                yield return AgesIssue.Warning($"{wheel.name} has no Wheeled Vehicle in its parents: move it under the vehicle object.", wheel);
            if (wheel.visual != null && wheel.visual != wheel.transform && wheel.transform.IsChildOf(wheel.visual))
                yield return AgesIssue.Error($"{wheel.name}: the visual must not be a parent of the wheel: pick a child mesh as the Visual.", wheel);
        }

        // Radius handle at the wheel; edits the shared Wheel Setup with Undo.
        void OnSceneGUI()
        {
            var wheel = (AgesVehicleWheel)target;
            var setup = wheel.setup;
            if (setup == null || Application.isPlaying) return;
            var vehicle = wheel.GetComponentInParent<AgesWheeledVehicle>();
            var up = vehicle != null ? vehicle.transform.up : wheel.transform.up;
            var forward = vehicle != null ? vehicle.transform.forward : wheel.transform.forward;
            var at = wheel.transform.position;
            Handles.color = Color.cyan;
            EditorGUI.BeginChangeCheck();
            var top = Handles.Slider(at + up * setup.radius, up, HandleUtility.GetHandleSize(at) * 0.08f, Handles.DotHandleCap, 0);
            var front = Handles.Slider(at + forward * setup.radius, forward, HandleUtility.GetHandleSize(at) * 0.08f, Handles.DotHandleCap, 0);
            if (!EditorGUI.EndChangeCheck()) return;
            float a = Vector3.Dot(top - at, up), b = Vector3.Dot(front - at, forward);
            float radius = Mathf.Abs(a - setup.radius) > Mathf.Abs(b - setup.radius) ? a : b;
            AgesUndo.Modify(setup, "Resize Wheel", () => { setup.radius = Mathf.Max(0.02f, radius); setup.NotifyEdited(); });
        }
    }

    [CustomEditor(typeof(AgesVehicleSurface)), CanEditMultipleObjects]
    sealed class VehicleSurfaceEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body) => AddFields(body);

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var surface = (AgesVehicleSurface)target;
            if (surface.GetComponentInChildren<Collider>() == null)
                yield return AgesIssue.Warning($"{surface.name} has no collider here or below, so no wheel reads this surface. Add a Collider.", surface);
        }
    }

    [CustomEditor(typeof(AgesVehicleWorldHost))]
    sealed class VehicleWorldEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var live = new StatsPanel();
            body.Add(live);
            var world = (AgesVehicleWorldHost)target;
            live.schedule.Execute(() =>
            {
                if (world == null) return;
                live.Set("Vehicles", world.Vehicles.Count.ToString());
                live.Set("Wheels", world.LastWheelCount.ToString());
                live.Set("Steps", world.StepCount.ToString());
                live.Set("Step time", $"{world.LastStepMilliseconds:F3} ms");
            }).Every(250);
        }
    }

#if AGES_VEHICLES_INPUTSYSTEM
    [CustomEditor(typeof(AgesVehicleInputSystem)), CanEditMultipleObjects]
    sealed class VehicleInputSystemEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var keys = new Label("Keyboard: W/S throttle and brake, A/D steer, Space handbrake, E/Q shift, R reset.\n" +
                                 "Gamepad: triggers, left stick, A handbrake, bumpers shift, Y reset.");
            keys.AddToClassList("ages-muted");
            keys.AddToClassList("ages-wrap-text");
            body.Add(keys);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var input = (AgesVehicleInputSystem)target;
            if (input.vehicle == null && input.GetComponent<AgesWheeledVehicle>() == null)
                yield return AgesIssue.Error("No vehicle: set Vehicle or add this next to a Wheeled Vehicle.", input).WithAssignFromScene<AgesWheeledVehicle>(input, "vehicle");
        }
    }
#endif
}
