// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>Setup checks shown inline, in the windows and by Tools/AGES/Vehicles/Validate All.</summary>
    public static class VehicleValidation
    {
        public static IEnumerable<AgesIssue> Vehicle(AgesWheeledVehicle vehicle)
        {
            var issues = new List<AgesIssue>();
            if (vehicle.setup == null)
            {
                issues.Add(AgesIssue.Error("No Vehicle Setup: the vehicle is not simulated.", vehicle)
                    .WithFix("Create setup", () => CreateSetup(vehicle)));
                return issues;
            }
            var model = VehicleModel.Of(vehicle);
            if (model.Wheels.Count == 0)
                issues.Add(AgesIssue.Error("No wheels: add a Vehicle Wheel component to each wheel object under the vehicle.", vehicle));
            if (model.Wheels.Count > AgesVehicleH.AGES_VEHICLE_MAX_WHEELS)
                issues.Add(AgesIssue.Error($"{model.Wheels.Count} wheels; the limit is {AgesVehicleH.AGES_VEHICLE_MAX_WHEELS}: remove the extra Vehicle Wheel components.", vehicle));
            foreach (var w in model.Wheels)
                if (w.Setup == null)
                    issues.Add(AgesIssue.Error($"Wheel {w.Component.name} has no Wheel Setup.", w.Component)
                        .WithFix("Create wheel setup", () => AgesFixes.Assign(w.Component, "setup", AgesFixes.CreateAsset<WheelSetupAsset>("Vehicles"))));
            if (model.Mass <= 0) issues.Add(AgesIssue.Error("The Rigidbody mass must be above zero: set Mass on the Rigidbody.", vehicle));

            var engine = vehicle.setup.engine;
            bool driven = model.Wheels.Any(w => w.Driven);
            bool hasThrust = vehicle.setup.thrusters.Any(t => t.maxThrustForce > 0);
            if (driven && (engine == null || engine.torqueCurve == null || engine.torqueCurve.length == 0))
                issues.Add(AgesIssue.Warning("Driven wheels but no engine torque curve: the vehicle will not move under throttle.", vehicle.setup)
                    .WithFix("Add engine", () => AddEngine(vehicle.setup)));
            if (!driven && model.Wheels.Count > 0 && engine != null)
                issues.Add(AgesIssue.Warning("The differential drives no wheel: check the drive type, axles and Engine flags in the vehicle setup.", vehicle.setup));
            if (!driven && engine == null && !hasThrust && model.Wheels.Count > 0)
                issues.Add(AgesIssue.Info("No engine and no thruster: this vehicle only rolls.", vehicle.setup));

            CentreOfMass(vehicle, model, issues);
            Axles(model, issues);
            var seen = new HashSet<WheelSetupAsset>();
            foreach (var w in model.Wheels)
            {
                if (w.Setup == null || w.SprungMass <= 0) continue;
                float travel = w.Setup.maxRaise + w.Setup.maxDrop;
                if (w.Sag > travel && seen.Add(w.Setup))
                {
                    var setup = w.Setup;
                    float wanted = w.SprungMass * VehicleModel.Gravity / Mathf.Max(0.01f, setup.maxDrop);
                    issues.Add(AgesIssue.Warning($"{setup.name}: spring too soft. {w.Component.name} carries {w.SprungMass:F0} kg and sags " +
                                                 $"{w.Sag * 100:F0} cm, more than its {travel * 100:F0} cm of travel.", setup)
                        .WithFix($"Spring to {wanted:F0} N/m", () => AgesUndo.Modify(setup, "Stiffen Spring", () => { setup.springRate = Mathf.Ceil(wanted / 100) * 100; setup.NotifyEdited(); })));
                }
                if (w.SprungMass < 0)
                    issues.Add(AgesIssue.Warning($"{w.Component.name} would need a negative load: the center of mass is outside the wheels. Move the center of mass between the wheels.", vehicle));
            }
            foreach (var w in model.Wheels.Where(w => w.Setup != null).Select(w => w.Setup).Distinct())
                issues.AddRange(WheelSetup(w));
            issues.AddRange(Setup(vehicle.setup));
            return issues;
        }

        static void CentreOfMass(AgesWheeledVehicle vehicle, VehicleModel model, List<AgesIssue> issues)
        {
            if (model.Wheels.Count == 0 || vehicle.setup.aerofoils.Count > 0) return;
            float centre = model.Wheels.Average(w => w.Position.y);
            float top = model.Wheels.Max(w => w.Position.y + (w.Setup != null ? w.Setup.radius : 0));
            float height = model.CentreOfMass.y - centre;
            if (model.CentreOfMass.y <= centre) return;
            void Lower() => AgesUndo.Modify(vehicle, "Lower Center of Mass", () =>
            {
                vehicle.centreOfMass = new Vector3(model.CentreOfMass.x, centre, model.CentreOfMass.z);
                vehicle.overrideCentreOfMass = true;
            });
            string text = $"The center of mass is {height * 100:F0} cm above the wheel centers";
            issues.Add((model.CentreOfMass.y > top
                ? AgesIssue.Warning(text + " and above the wheels: expect roll-overs.", vehicle)
                : AgesIssue.Info(text + "; lower it if the vehicle rolls too easily.", vehicle)).WithFix("Lower to wheel centers", Lower));
        }

        static void Axles(VehicleModel model, List<AgesIssue> issues)
        {
            foreach (var w in model.Wheels)
            {
                if (Mathf.Abs(w.Position.x) < 0.02f) continue; // single centre wheel
                bool mirrored = model.Wheels.Any(o => o.Component != w.Component
                    && Mathf.Abs(o.Position.x + w.Position.x) < 0.02f
                    && Mathf.Abs(o.Position.z - w.Position.z) < 0.02f
                    && Mathf.Abs(o.Position.y - w.Position.y) < 0.02f
                    && o.Setup == w.Setup);
                if (!mirrored)
                    issues.Add(AgesIssue.Warning($"Asymmetric axle: {w.Component.name} has no mirrored wheel with the same setup, " +
                                                 "so the vehicle will pull to one side. Add the mirrored wheel or give both wheels the same setup.", w.Component));
            }
        }

        public static IEnumerable<AgesIssue> WheelSetup(WheelSetupAsset w)
        {
            if (w.radius <= 0) yield return AgesIssue.Error($"{w.name}: radius must be above zero.", w)
                .WithFix("Set 0.32 m", () => AgesUndo.Modify(w, "Set wheel radius", () => w.radius = 0.32f));
            if (w.springRate <= 0) yield return AgesIssue.Error($"{w.name}: spring rate must be above zero.", w)
                .WithFix("Set 25000 N/m", () => AgesUndo.Modify(w, "Set spring rate", () => w.springRate = 25000f));
            if (w.mass <= 0) yield return AgesIssue.Error($"{w.name}: mass must be above zero.", w)
                .WithFix("Set 20 kg", () => AgesUndo.Modify(w, "Set wheel mass", () => w.mass = 20f));
            if (w.maxDrop > w.radius && w.radius > 0)
                yield return AgesIssue.Warning($"{w.name}: the suspension drops {w.maxDrop * 100:F0} cm, more than the " +
                                               $"{w.radius * 100:F0} cm wheel radius. Are the units meters?", w)
                    .WithFix("Limit the drop to the radius", () => AgesUndo.Modify(w, "Limit suspension drop", () => w.maxDrop = w.radius));
        }

        public static IEnumerable<AgesIssue> Engine(EngineSetupAsset e)
        {
            if (e.torqueCurve == null || e.torqueCurve.length == 0)
                yield return AgesIssue.Warning($"{e.name}: no torque curve, so there is no engine.", e)
                    .WithFix("Default curve", () => AgesUndo.Modify(e, "Add Torque Curve", () => { e.torqueCurve = EngineSetupAsset.DefaultTorqueCurve(); e.NotifyEdited(); }));
            if (e.maxRpm <= e.idleRpm) yield return AgesIssue.Error($"{e.name}: max RPM must be above idle RPM.", e)
                .WithFix("Set max RPM to idle + 3000", () => AgesUndo.Modify(e, "Set max RPM", () => { e.maxRpm = e.idleRpm + 3000f; e.NotifyEdited(); }));
        }

        public static IEnumerable<AgesIssue> Transmission(TransmissionSetupAsset t, EngineSetupAsset engine = null)
        {
            if (t.forwardRatios == null || t.forwardRatios.Length == 0)
                yield return AgesIssue.Error($"{t.name}: at least one forward gear is needed: add a ratio to Forward Ratios.", t);
            else if (t.forwardRatios.Any(r => r <= 0) || (t.reverseRatios != null && t.reverseRatios.Any(r => r <= 0)))
                yield return AgesIssue.Error($"{t.name}: gear ratios must be positive (reverse included): correct the Forward and Reverse Ratios.", t);
            if (t.type == TransmissionType.Automatic && t.changeUpRpm <= t.changeDownRpm)
                yield return AgesIssue.Error($"{t.name}: shift-up RPM must be above shift-down RPM: raise Change Up Rpm or lower Change Down Rpm.", t);
            if (engine != null && t.type == TransmissionType.Automatic && t.changeUpRpm >= engine.maxRpm)
                yield return AgesIssue.Warning($"{t.name}: shifts up at {t.changeUpRpm:F0} rpm, which the engine cannot reach (limit {engine.maxRpm:F0} rpm).", t)
                    .WithFix("Shift below limit", () => AgesUndo.Modify(t, "Fix Shift Point", () => { t.changeUpRpm = engine.maxRpm * 0.9f; t.NotifyEdited(); }));
        }

        public static IEnumerable<AgesIssue> Setup(VehicleSetupAsset v)
        {
            if (v.engine != null)
                foreach (var i in Engine(v.engine)) yield return i;
            if (v.transmission != null)
                foreach (var i in Transmission(v.transmission, v.engine)) yield return i;
            for (int i = 0; i < v.aerofoils.Count; i++)
                if (v.aerofoils[i].area <= 0)
                    yield return AgesIssue.Warning($"{v.name}: aerofoil {i} has no area, so it does nothing.", v).At($"aerofoils.Array.data[{i}].area");
            for (int i = 0; i < v.thrusters.Count; i++)
                if (v.thrusters[i].maxThrustForce <= 0)
                    yield return AgesIssue.Info($"{v.name}: thruster {i} has no force.", v);
        }

        static string FolderFor(Object asset)
        {
            string path = asset != null ? AssetDatabase.GetAssetPath(asset) : null;
return Ages.EditorKit.AgesPaths.NextTo(path, "Vehicles");
        }

        static T CreateAsset<T>(Object near, string name) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath($"{FolderFor(near)}/{name}.asset"));
            Undo.RegisterCreatedObjectUndo(asset, "Create " + name);
            return asset;
        }

        static void CreateSetup(AgesWheeledVehicle vehicle)
        {
            var setup = CreateAsset<VehicleSetupAsset>(null, vehicle.name + " Setup");
            setup.engine = CreateAsset<EngineSetupAsset>(setup, vehicle.name + " Engine");
            EditorUtility.SetDirty(setup);
            AgesUndo.Modify(vehicle, "Assign Vehicle Setup", () => vehicle.setup = setup);
        }

        static void AddEngine(VehicleSetupAsset setup)
        {
            if (setup.engine != null)
            {
                AgesUndo.Modify(setup.engine, "Add Torque Curve", () => { setup.engine.torqueCurve = EngineSetupAsset.DefaultTorqueCurve(); setup.engine.NotifyEdited(); });
                return;
            }
            var engine = CreateAsset<EngineSetupAsset>(setup, setup.name + " Engine");
            AgesUndo.Modify(setup, "Add Engine", () => { setup.engine = engine; setup.NotifyEdited(); });
        }

        [MenuItem("Tools/AGES/Vehicles/Validate All", priority = 20)]
        [AgesTool(VehicleSystem.Package, "Validate All Vehicles", Order = 30,
                  Description = "Checks every vehicle in the open scenes and every setup asset")]
        public static void ValidateAll()
        {
            var issues = new List<AgesIssue>();
            foreach (var v in Object.FindObjectsByType<AgesWheeledVehicle>())
                issues.AddRange(Vehicle(v));
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(WheelSetupAsset)))
                issues.AddRange(WheelSetup(AssetDatabase.LoadAssetAtPath<WheelSetupAsset>(AssetDatabase.GUIDToAssetPath(guid))));
            foreach (string guid in AssetDatabase.FindAssets("t:" + nameof(VehicleSetupAsset)))
                issues.AddRange(Setup(AssetDatabase.LoadAssetAtPath<VehicleSetupAsset>(AssetDatabase.GUIDToAssetPath(guid))));
            var messages = issues.GroupBy(i => i.Message).Select(g => g.First()).ToList();
            foreach (var i in messages)
            {
                if (i.Severity == AgesSeverity.Error) Debug.LogError($"[ages:vehicle] {i.Message}", i.Context);
                else if (i.Severity == AgesSeverity.Warning) Debug.LogWarning($"[ages:vehicle] {i.Message}", i.Context);
                else Debug.Log($"[ages:vehicle] {i.Message}", i.Context);
            }
            Debug.Log($"[ages:vehicle] Validate All: {messages.Count(i => i.Severity == AgesSeverity.Error)} errors, " +
                      $"{messages.Count(i => i.Severity == AgesSeverity.Warning)} warnings");
        }
    }
}
