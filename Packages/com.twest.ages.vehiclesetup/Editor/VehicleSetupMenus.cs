// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.VehicleSetup.EditorTools
{
    /// <summary>Menu commands and presets of the package.</summary>
    public static class VehicleSetupMenus
    {
        const string P = VehicleEditorUtil.Package;

        [MenuItem("GameObject/AGES/Vehicle Setup/Set Up Selected Vehicle", false, 10)]
        [MenuItem("Tools/AGES/Vehicle Setup/Set Up Selected Vehicles", false, 10)]
        static void SetUpSelected()
        {
            foreach (var go in Selection.gameObjects)
            {
                if (EditorUtility.IsPersistent(go)) continue;
                var (done, problems) = VehicleEditorUtil.SetUp(go);
                foreach (var p in problems) Debug.LogWarning($"[ages:vehiclesetup] {go.name}: {p}", go);
                if (done.Count > 0) Debug.Log($"[ages:vehiclesetup] {go.name}: set up {string.Join(", ", done)}.", go);
            }
        }

        [MenuItem("GameObject/AGES/Vehicle Setup/Set Up Selected Vehicle", true)]
        [MenuItem("Tools/AGES/Vehicle Setup/Set Up Selected Vehicles", true)]
        static bool CanSetUpSelected() => Selection.activeGameObject != null && !EditorUtility.IsPersistent(Selection.activeGameObject);

        [MenuItem("GameObject/AGES/Vehicle Setup/Pickup", false, 20)]
        [AgesPreset(P, "Vehicle Setup", "Pickup", Order = 0, Description = "A pickup with AGES vehicle physics, seats, tow and winch points. Press Play and drive it with the Vehicle Controller sliders.")]
        public static GameObject Pickup() => Make(VehiclePresetKind.Pickup);

        [MenuItem("GameObject/AGES/Vehicle Setup/Box Truck", false, 21)]
        [AgesPreset(P, "Vehicle Setup", "Box Truck", Order = 1, Description = "A heavy box truck with dual rear wheels, set up the same way.")]
        public static GameObject BoxTruck() => Make(VehiclePresetKind.BoxTruck);

        [MenuItem("GameObject/AGES/Vehicle Setup/Bucket Truck", false, 22)]
        [AgesPreset(P, "Vehicle Setup", "Bucket Truck", Order = 2, Description = "A four-wheel-drive bucket truck with outriggers, a working boom and a basket seat.")]
        public static GameObject BucketTruck() => Make(VehiclePresetKind.BucketTruck);

        static GameObject Make(VehiclePresetKind kind)
        {
            var go = VehicleMockups.Build(kind);
            go.transform.position = Vector3.zero;
            VehicleEditorUtil.PersistMaterials(go);
            VehicleEditorUtil.Place(go, "Add " + go.name);
            var (_, problems) = VehicleEditorUtil.SetUp(go, new VehicleSetupOptions { kind = kind });
            foreach (var p in problems) Debug.LogWarning($"[ages:vehiclesetup] {go.name}: {p}", go);
            Selection.activeGameObject = go;
            return go;
        }
    }
}
