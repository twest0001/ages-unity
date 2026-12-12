// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Common layout of the vehicle inspectors: AGES base plus the vehicle styles.</summary>
    public abstract class VehicleInspector : AgesInspector
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = base.CreateInspectorGUI();
            VehicleUI.Style(root);
            return root;
        }

        protected AgesSection Section(VisualElement parent, string title, string key, bool open, params string[] paths)
        {
            var section = new AgesSection(title, "vehicle-" + key, open);
            foreach (string p in paths) section.Add(Field(p));
            parent.Add(section);
            return section;
        }

        /// <summary>A chart rebuilt whenever the object changes.</summary>
        void Live(VisualElement parent, System.Action update)
        {
            update();
            parent.TrackSerializedObjectValue(serializedObject, _ => update());
        }

        internal void Chart(VisualElement parent, string xUnit, string yUnit, System.Action<XYChart> fill)
        {
            var chart = new XYChart(xUnit, yUnit);
            parent.Add(chart);
            Live(chart, () => fill(chart));
        }

        protected AgesSection UeValues(VisualElement parent, string key)
        {
            var section = new AgesSection("UE values", "vehicle-ue-" + key, false);
            var note = new Label("The same values in UE authoring units. Type a value from an existing setup here.");
            note.AddToClassList("ages-muted");
            note.AddToClassList("ages-wrap-text");
            section.Add(note);
            parent.Add(section);
            return section;
        }

        protected void Converted(VisualElement parent, string label, string path, float factor, string tip) =>
            parent.Add(VehicleUI.Converted(label, serializedObject, path, factor, tip));
    }

    [CustomEditor(typeof(WheelSetupAsset)), CanEditMultipleObjects]
    sealed class WheelSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            Section(body, "Wheel", "wheel", true, "radius", "width", "mass", "flags");
            Section(body, "Suspension", "suspension", true, "maxRaise", "maxDrop", "springRate", "dampingRatio", "wheelLoadRatio",
                "rollbarScaling", "suspensionSmoothing", "suspensionAxis", "forceOffset", "springPreload");
            Section(body, "Tyre", "tyre", true, "corneringStiffness", "frictionMultiplier", "sideSlipModifier", "slipThreshold",
                "skidThreshold", "lateralSlipGraph");
            Section(body, "Steering and brakes", "controls", true, "maxSteerAngle", "maxBrakeTorque", "maxHandbrakeTorque", "maxWheelspinRotation");
            Section(body, "Advanced", "wheel-advanced", false, "sweepShape", "externalTorqueCombine");

            var ue = UeValues(body, "wheel");
            Converted(ue, "Wheel radius (cm)", "radius", 0.01f, "UE: Wheel Radius");
            Converted(ue, "Wheel width (cm)", "width", 0.01f, "UE: Wheel Width");
            Converted(ue, "Max raise (cm)", "maxRaise", 0.01f, "UE: Suspension Max Raise");
            Converted(ue, "Max drop (cm)", "maxDrop", 0.01f, "UE: Suspension Max Drop");
            Converted(ue, "Spring rate", "springRate", 100f, "UE: Spring Rate (N/cm-like; 250 here is 25 000 N/m)");
            Converted(ue, "Cornering stiffness", "corneringStiffness", 100f, "UE: Cornering Stiffness (1000 here is 100 000 N/rad)");
            Converted(ue, "Slip threshold (cm/s)", "slipThreshold", 0.01f, "UE: Slip Threshold");
            Converted(ue, "Skid threshold (cm/s)", "skidThreshold", 0.01f, "UE: Skid Threshold");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => VehicleValidation.WheelSetup((WheelSetupAsset)target);
    }

    [CustomEditor(typeof(EngineSetupAsset)), CanEditMultipleObjects]
    sealed class EngineSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            Section(body, "Engine", "engine", true, "maxTorque", "maxRpm", "idleRpm", "torqueCurve");
            var chart = new AgesSection("Torque and power", "vehicle-torque-chart");
            Chart(chart, "rpm", "", c => VehicleCharts.Torque(c, (EngineSetupAsset)target));
            body.Add(chart);
            Section(body, "Rev behaviour", "revs", false, "brakeEffect", "revUpMoi", "revDownRate");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => VehicleValidation.Engine((EngineSetupAsset)target);
    }

    [CustomEditor(typeof(TransmissionSetupAsset)), CanEditMultipleObjects]
    sealed class TransmissionSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            Section(body, "Gearbox", "gearbox", true, "type", "autoReverse", "forwardRatios", "reverseRatios", "finalDriveRatio", "efficiency");
            Section(body, "Shifting", "shifting", true, "changeUpRpm", "changeDownRpm", "gearChangeTime");
            var chart = new AgesSection("Speed per gear (0.33 m wheel)", "vehicle-gear-chart");
            Chart(chart, "km/h", "rpm", c => VehicleCharts.Gears(c, (TransmissionSetupAsset)target, null, 0.33f));
            body.Add(chart);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => VehicleValidation.Transmission((TransmissionSetupAsset)target);
    }

    [CustomEditor(typeof(SteeringSetupAsset)), CanEditMultipleObjects]
    sealed class SteeringSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            Section(body, "Steering", "steering", true, "type", "angleRatio", "speedCurve");
            var chart = new AgesSection("Lock over speed (50° wheel)", "vehicle-steer-chart");
            Chart(chart, "km/h", "°", c => VehicleCharts.Steering(c, (SteeringSetupAsset)target, 50));
            body.Add(chart);
        }
    }

    [CustomEditor(typeof(ArcadeSetupAsset)), CanEditMultipleObjects]
    sealed class ArcadeSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("flags"));
            Section(body, "Torque control", "arcade-torque", true, "yawTorqueScaling", "yawFromSteering", "yawFromRollTorqueScaling",
                "pitchTorqueScaling", "rollTorqueScaling", "rollFromSteering", "torqueRotationDamping");
            Section(body, "Target rotation", "arcade-target", false, "rollControlScaling", "rollMaxAngle", "pitchControlScaling",
                "pitchMaxAngle", "rotationStiffness", "targetRotationDamping", "maxAccel", "autoCentreRollStrength",
                "autoCentrePitchStrength", "autoCentreYawStrength");
            Section(body, "Stabilize", "arcade-stabilize", false, "altitudeHold", "positionHold");
        }
    }

    [CustomEditor(typeof(InputResponseAsset)), CanEditMultipleObjects]
    sealed class InputResponseEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            Section(body, "Driving inputs", "input-drive", true, "throttle", "brake", "steering", "handbrake");
            Section(body, "Flight inputs", "input-flight", false, "pitch", "roll", "yaw");
            Section(body, "Stopping and reverse", "input-stop", true, "flags", "idleBrakeInput", "stopThreshold", "wrongDirectionThreshold");
            var times = new Label();
            times.AddToClassList("ages-muted");
            times.AddToClassList("ages-wrap-text");
            body.Add(times);
            void Update()
            {
                var a = (InputResponseAsset)target;
                string T(InputRate r) => r.rise > 0 ? $"{1 / r.rise:0.##} s" : "never";
                times.text = $"Time to full input: throttle {T(a.throttle)}, brake {T(a.brake)}, steering {T(a.steering)}.";
            }
            Update();
            times.TrackSerializedObjectValue(serializedObject, _ => Update());
        }
    }

    [CustomEditor(typeof(VehicleSetupAsset)), CanEditMultipleObjects]
    sealed class VehicleSetupEditor : VehicleInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var parts = Section(body, "Parts", "parts", true);
            Part<EngineSetupAsset>(parts, "engine", "Engine");
            Part<TransmissionSetupAsset>(parts, "transmission", "Gearbox");
            Part<SteeringSetupAsset>(parts, "steering", "Steering");
            Part<ArcadeSetupAsset>(parts, "arcade", "Arcade");
            Part<InputResponseAsset>(parts, "input", "Input Response");
            Section(body, "Drivetrain", "drivetrain", true, "differential", "frontRearSplit");
            var aero = Section(body, "Aerodynamics", "aero", true, "dragCoefficient", "downforceCoefficient", "dragArea", "aerofoils");
            var add = new VisualElement();
            add.AddToClassList("ages-row");
            add.AddToClassList("ages-wrap");
            add.Add(AddFoil("Add wing", ControlSurface.Wing));
            add.Add(AddFoil("Add elevator", ControlSurface.Elevator));
            add.Add(AddFoil("Add rudder", ControlSurface.Rudder));
            aero.Add(add);
            Section(body, "Thrusters", "thrusters", false, "thrusters");
            Section(body, "Sleeping", "sleep", false, "sleepThreshold", "sleepSlopeLimit");
            Section(body, "Advanced", "vehicle-advanced", false, "flags");
            var ue = UeValues(body, "vehicle");
            Converted(ue, "Sleep threshold (cm/s)", "sleepThreshold", 0.01f, "UE: Sleep Threshold");
            Converted(ue, "Drag area (cm²)", "dragArea", 0.0001f, "UE: Chassis Width × Chassis Height");
        }

        Button AddFoil(string text, ControlSurface type) => new Button(() =>
        {
            var list = serializedObject.FindProperty("aerofoils");
            list.arraySize++;
            var f = AerofoilSetup.Default;
            var e = list.GetArrayElementAtIndex(list.arraySize - 1);
            e.FindPropertyRelative("type").intValue = (int)type;
            e.FindPropertyRelative("offset").vector3Value = Vector3.zero;
            e.FindPropertyRelative("upAxis").vector3Value = type == ControlSurface.Rudder ? Vector3.right : Vector3.up;
            e.FindPropertyRelative("area").floatValue = f.area;
            e.FindPropertyRelative("camber").floatValue = type == ControlSurface.Wing ? f.camber : 0;
            e.FindPropertyRelative("maxControlAngle").floatValue = 12;
            e.FindPropertyRelative("stallAngle").floatValue = f.stallAngle;
            e.FindPropertyRelative("liftMultiplier").floatValue = f.liftMultiplier;
            e.FindPropertyRelative("dragMultiplier").floatValue = f.dragMultiplier;
            serializedObject.ApplyModifiedProperties();
        }) { text = text };

        // An asset field with a Create button while it is empty.
        void Part<T>(VisualElement parent, string path, string label) where T : ScriptableObject
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var field = Field(path, label);
            field.AddToClassList("ages-grow");
            row.Add(field);
            var property = serializedObject.FindProperty(path);
            var create = new Button(() =>
            {
                string asset = AssetDatabase.GetAssetPath(target);
                string folder = string.IsNullOrEmpty(asset) ? "Assets" : System.IO.Path.GetDirectoryName(asset).Replace('\\', '/');
                var part = CreateInstance<T>();
                AssetDatabase.CreateAsset(part, AssetDatabase.GenerateUniqueAssetPath($"{folder}/{target.name} {label}.asset"));
                Undo.RegisterCreatedObjectUndo(part, "Create " + label);
                property.objectReferenceValue = part;
                serializedObject.ApplyModifiedProperties();
            }) { text = "Create" };
            row.Add(create);
            void Show() => create.style.display = property.objectReferenceValue == null && targets.Length == 1 ? DisplayStyle.Flex : DisplayStyle.None;
            Show();
            create.TrackPropertyValue(property, _ => Show());
            parent.Add(row);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => VehicleValidation.Setup((VehicleSetupAsset)target);
    }
}
