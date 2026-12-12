// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.Physics.Demo;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Physics.EditorTools
{
    /// <summary>The camera, light and demo object of each sample scene (also used by the video recorder).</summary>
    public static class PhysicsSampleScenes
    {
        public static void View(AgesDemoScenario scenario, out Vector3 eye, out Vector3 target)
        {
            switch (scenario)
            {
                case AgesDemoScenario.Stacking: eye = new Vector3(3, 8, -25); target = new Vector3(0, 5.2f, 0); break;
                case AgesDemoScenario.Pile: eye = new Vector3(0, 21, -27); target = new Vector3(0, 3, 0); break;
                case AgesDemoScenario.Joints: eye = new Vector3(0.5f, 6, -17); target = new Vector3(0.5f, 4, 0); break;
                case AgesDemoScenario.Queries: eye = new Vector3(0, 20, -17); target = new Vector3(0, 0, -1); break;
                case AgesDemoScenario.Coexistence: eye = new Vector3(0, 17, -19); target = new Vector3(0, 0, -0.5f); break;
                default: eye = new Vector3(10, 11, -15); target = new Vector3(0, 2.5f, 0); break;
            }
        }

        /// <summary>Fills the open scene: camera, sun and a demo object that has not built yet.</summary>
        public static AgesPhysicsDemo Populate(AgesDemoScenario scenario)
        {
            var camera = new GameObject("Main Camera", typeof(Camera)).GetComponent<Camera>();
            camera.tag = "MainCamera";
            camera.fieldOfView = 45;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.12f, 0.14f, 0.18f);
            View(scenario, out var eye, out var target);
            camera.transform.SetPositionAndRotation(eye, Quaternion.LookRotation(target - eye));
            var sun = new GameObject("Sun", typeof(Light)).GetComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.3f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(52, -28, 0);

            var go = new GameObject("AGES " + scenario + " Demo");
            go.AddComponent<AgesPhysicsWorld>();
            var demo = go.AddComponent<AgesPhysicsDemo>();
            demo.scenario = scenario;
            return demo;
        }

        /// <summary>Writes the six scenes into the package's Samples~ folder.</summary>
        public static void WriteSampleScenes()
        {
            const string temp = "Assets/AgesPhysicsSampleTemp";
            var package = UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(PhysicsSampleScenes).Assembly);
            string folder = Path.Combine(package.resolvedPath, "Samples~", "PhysicsSample");
            Directory.CreateDirectory(folder);
            if (!AssetDatabase.IsValidFolder(temp)) AssetDatabase.CreateFolder("Assets", Path.GetFileName(temp));
            foreach (AgesDemoScenario scenario in System.Enum.GetValues(typeof(AgesDemoScenario)))
            {
                var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                Populate(scenario);
                string path = $"{temp}/{scenario}.unity";
                EditorSceneManager.SaveScene(scene, path);
                File.Copy(path, Path.Combine(folder, scenario + ".unity"), true);
                File.Copy(path + ".meta", Path.Combine(folder, scenario + ".unity.meta"), true);
            }
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            AssetDatabase.DeleteAsset(temp);
            Debug.Log("[ages:phys] sample scenes written to " + folder);
        }
    }
}
