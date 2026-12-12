// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>GameObject/AGES/Vehicles: ready-made vehicles, a world and the test track.</summary>
    public static class VehicleMenu
    {
        public const string SetupFolder = "Assets/AGES Vehicle Setups";

        /// <summary>Saves a setup asset once; later vehicles of the same kind share it.</summary>
        public static ScriptableObject Save(ScriptableObject asset, string name, string folder)
        {
            string path = $"{folder}/{name}.asset";
            var existing = AssetDatabase.LoadAssetAtPath(path, asset.GetType()) as ScriptableObject;
            if (existing != null)
            {
                Object.DestroyImmediate(asset);
                return existing;
            }
            if (!AssetDatabase.IsValidFolder(folder))
            {
                Directory.CreateDirectory(folder);
                AssetDatabase.Refresh();
            }
            AssetDatabase.CreateAsset(asset, path);
            return asset;
        }

        static ScriptableObject Persist(ScriptableObject asset, string name) => Save(asset, name, SetupFolder);

        delegate AgesWheeledVehicle Rig(Vector3 position, Quaternion rotation, Color color, VehicleRigs.Persist persist, string name);

        static void Create(Rig rig, Color color, string name, MenuCommand command)
        {
            var view = SceneView.lastActiveSceneView;
            var at = view != null ? view.pivot : Vector3.zero;
            at.y = Mathf.Max(at.y, 1f);
            var vehicle = rig(at, Quaternion.identity, color, Persist, name).Activate();
            var go = vehicle.gameObject;
#if AGES_VEHICLES_INPUTSYSTEM
            go.AddComponent<AgesVehicleInputSystem>();
#endif
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            AgesUndo.Created(go, "Create " + name);
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/Vehicles/Sedan", false, 10)]
        static void Sedan(MenuCommand c) => Create(VehicleRigs.Sedan, new Color(0.1f, 0.35f, 0.8f), "Sedan", c);

        [MenuItem("GameObject/AGES/Vehicles/Truck 6x6", false, 11)]
        static void Truck(MenuCommand c) => Create(VehicleRigs.Truck, new Color(0.85f, 0.5f, 0.1f), "Truck 6x6", c);

        [MenuItem("GameObject/AGES/Vehicles/Glider", false, 12)]
        static void Glider(MenuCommand c) => Create(VehicleRigs.Glider, new Color(0.8f, 0.15f, 0.15f), "Glider", c);

        [MenuItem("GameObject/AGES/Vehicles/Vehicle World", false, 30)]
        static void World()
        {
            var go = new GameObject("AGES Vehicle World", typeof(AgesVehicleWorldHost));
            AgesUndo.Created(go, "Create Vehicle World");
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/Vehicles/Test Track", false, 31)]
        static void Track()
        {
            var go = VehicleTrack.Build();
            AgesUndo.Created(go, "Create Test Track");
            Selection.activeGameObject = go;
        }
    }
}
