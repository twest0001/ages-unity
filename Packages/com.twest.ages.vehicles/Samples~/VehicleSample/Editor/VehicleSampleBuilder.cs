// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Vehicles.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Vehicles.Samples
{
    /// <summary>Builds the sample scene (test track, sedan, 6x6 truck, glider, HUD) from primitives.</summary>
    public static class VehicleSampleBuilder
    {
        [MenuItem("Tools/AGES/Vehicles/Build Sample Scene", priority = 2202)]
        public static void Build()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            const string Folder = VehicleMenu.SetupFolder + "/Sample";
            ScriptableObject Persist(ScriptableObject asset, string name) => VehicleMenu.Save(asset, name, Folder);

            VehicleTrack.Build();
            var sedan = VehicleRigs.Sedan(new Vector3(0, 0.6f, 0), Quaternion.identity, new Color(0.1f, 0.35f, 0.8f), Persist).Activate();
            var truck = VehicleRigs.Truck(new Vector3(6, 0.9f, 0), Quaternion.identity, new Color(0.85f, 0.5f, 0.1f), Persist).Activate();
            var glider = VehicleRigs.Glider(new Vector3(-6, 0.8f, 0), Quaternion.identity, new Color(0.8f, 0.15f, 0.15f), Persist).Activate();
            var vehicles = new[] { sedan, truck, glider };
#if AGES_VEHICLES_SAMPLE_INPUT
            foreach (var v in vehicles) v.gameObject.AddComponent<AgesVehicleInputSystem>();
#endif
            var director = new GameObject("Sample Director").AddComponent<VehicleSampleDirector>();
            director.vehicles = vehicles;
            director.view = Camera.main;
            new GameObject("AGES Vehicle World", typeof(AgesVehicleWorldHost));

            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, $"{Folder}/VehicleSample.unity");
        }
    }
}
