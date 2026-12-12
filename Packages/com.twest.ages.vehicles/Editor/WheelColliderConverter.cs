// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>
    /// Turns a WheelCollider rig into an AGES vehicle (DESIGN 9.4). Spring, damper and
    /// geometry carry over; the tyre values are approximations and are logged as such.
    /// </summary>
    public static class WheelColliderConverter
    {
        const string Menu = "Tools/AGES/Vehicles/Convert WheelCollider Rig";
        const string RemoveMenu = Menu + " (remove colliders)";

        [MenuItem(Menu, true)]
        static bool CanConvert() => Selection.activeGameObject != null && Selection.activeGameObject.GetComponentInChildren<WheelCollider>() != null;

        [MenuItem(Menu, priority = 2200)]
        static void ConvertSelected() => ConvertSelection(false);

        [MenuItem(RemoveMenu, true)]
        static bool CanConvertAndRemove() => CanConvert();

        [MenuItem(RemoveMenu, priority = 2201)]
        static void ConvertAndRemove() => ConvertSelection(true);

        static void ConvertSelection(bool remove)
        {
            var root = Selection.activeGameObject;
            string folder = $"{VehicleMenu.SetupFolder}/{root.name}";
            using (AgesUndo.Group("Convert WheelCollider Rig"))
                Convert(root, remove, (asset, name) => VehicleMenu.Save(asset, name, folder));
        }

        /// <summary>
        /// Converts every WheelCollider under <paramref name="root"/>. The WheelColliders are
        /// disabled, or removed with <paramref name="remove"/>. Setup assets stay in memory
        /// without <paramref name="persist"/>. Returns the notes that were logged.
        /// </summary>
        public static List<string> Convert(GameObject root, bool remove = false, VehicleRigs.Persist persist = null)
        {
            var notes = new List<string>();
            var colliders = root.GetComponentsInChildren<WheelCollider>();
            if (colliders.Length == 0)
            {
                notes.Add($"{root.name}: no WheelCollider found.");
                Debug.LogWarning("[ages:vehicle] " + notes[0], root);
                return notes;
            }
            var body = root.GetComponent<Rigidbody>();
            if (body == null) body = Undo.AddComponent<Rigidbody>(root);
            var vehicle = root.GetComponent<AgesWheeledVehicle>();
            if (vehicle == null) vehicle = Undo.AddComponent<AgesWheeledVehicle>(root);
            Undo.RecordObject(vehicle, "Convert Rig");

            T New<T>(string name) where T : ScriptableObject
            {
                var asset = ScriptableObject.CreateInstance<T>();
                asset.name = name;
                return asset;
            }
            T Keep<T>(T asset) where T : ScriptableObject => persist == null ? asset : (T)persist(asset, asset.name);

            var setup = New<VehicleSetupAsset>(root.name + " Setup");
            setup.engine = Keep(New<EngineSetupAsset>(root.name + " Engine"));
            setup.transmission = Keep(New<TransmissionSetupAsset>(root.name + " Gearbox"));
            setup.steering = Keep(New<SteeringSetupAsset>(root.name + " Steering"));
            setup.differential = Differential.RearWheelDrive;
            vehicle.setup = Keep(setup);

            // The wheels first, so the load per wheel is known for the damper and tyre mapping.
            var inverse = Quaternion.Inverse(root.transform.rotation);
            var wheels = new List<AgesVehicleWheel>();
            float front = float.MinValue;
            foreach (var c in colliders)
            {
                var go = new GameObject(c.name + " (AGES)");
                Undo.RegisterCreatedObjectUndo(go, "Convert Rig");
                go.transform.SetParent(c.transform.parent != null && c.transform != root.transform ? c.transform.parent : root.transform, false);
                go.transform.SetPositionAndRotation(c.transform.TransformPoint(c.center), root.transform.rotation);
                wheels.Add(go.AddComponent<AgesVehicleWheel>());
                front = Mathf.Max(front, (inverse * (go.transform.position - root.transform.position)).z);
            }
            var model = VehicleModel.Of(vehicle);
            bool anySteered = colliders.Any(c => Mathf.Abs(c.steerAngle) > 0.01f);
            var made = new Dictionary<string, WheelSetupAsset>();
            for (int i = 0; i < colliders.Length; i++)
            {
                var c = colliders[i];
                var wheel = wheels[i];
                var entry = model.Wheels.Find(w => w.Component == wheel);
                float sprung = Mathf.Max(1f, entry.SprungMass);
                bool steered = anySteered ? Mathf.Abs(c.steerAngle) > 0.01f : entry.Position.z > front - 0.05f;
                bool isFront = entry.Position.z > front - 0.05f;
                var spring = c.suspensionSpring;
                var side = c.sidewaysFriction;

                var w = ScriptableObject.CreateInstance<WheelSetupAsset>();
                w.radius = c.radius * Mathf.Abs(c.transform.lossyScale.y);
                w.mass = c.mass;
                w.maxDrop = spring.targetPosition * c.suspensionDistance;
                w.maxRaise = (1 - spring.targetPosition) * c.suspensionDistance;
                w.springRate = spring.spring;
                w.dampingRatio = Mathf.Clamp01(spring.damper / (2 * Mathf.Sqrt(Mathf.Max(1f, spring.spring * sprung))));
                w.corneringStiffness = Mathf.Clamp(side.stiffness * side.extremumValue * sprung * VehicleModel.Gravity /
                                                   Mathf.Max(0.02f, side.extremumSlip), 5000, 400000);
                w.frictionMultiplier = Mathf.Clamp(c.forwardFriction.stiffness * 2, 0.1f, 6);
                w.forceOffset = Vector3.up * c.forceAppPointDistance;
                w.flags = WheelFlags.Brake | (steered ? WheelFlags.Steering : 0) | (isFront ? 0 : WheelFlags.Engine | WheelFlags.Handbrake);
                if (steered && Mathf.Abs(c.steerAngle) > 0.01f) w.maxSteerAngle = Mathf.Abs(c.steerAngle);

                // Wheels with the same values share one asset.
                string key = JsonUtility.ToJson(w);
                if (!made.TryGetValue(key, out var shared))
                {
                    w.name = $"{root.name} Wheel {made.Count + 1}";
                    made[key] = shared = Keep(w);
                    notes.Add($"{shared.name}: cornering stiffness {shared.corneringStiffness:F0} N/rad and friction multiplier " +
                              $"{shared.frictionMultiplier:F2} are approximate; tune them.");
                }
                else Object.DestroyImmediate(w);
                wheel.setup = shared;
                EditorUtility.SetDirty(wheel);

                if (remove) Undo.DestroyObjectImmediate(c);
                else
                {
                    Undo.RecordObject(c, "Convert Rig");
                    c.enabled = false;
                }
            }
            notes.Add($"{root.name}: {colliders.Length} wheels, rear-wheel drive with the default engine and gearbox. " +
                      "Assign each wheel's visual mesh on its Vehicle Wheel.");
            EditorUtility.SetDirty(vehicle);
            foreach (var n in notes) Debug.Log("[ages:vehicle] " + n, root);
            return notes;
        }
    }
}
