// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Samples.Nav
{
    /// <summary>Builds the sample scene: a walled yard with two gaps; two teams cross it and re-plan when one gap closes.</summary>
    public static class NavSampleScene
    {
        [MenuItem("Tools/AGES/Navigation/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.38f, 0.42f, 0.5f);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.25f;
            sun.color = new Color(1f, 0.96f, 0.9f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(52f, -35f, 0f);

            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.04f, 0.05f, 0.07f);
            camera.fieldOfView = 52f;
            camera.farClipPlane = 120f;
            cameraObject.transform.SetPositionAndRotation(new Vector3(0f, 31f, -25f), Quaternion.Euler(51f, 0f, 0f));
            cameraObject.AddComponent<UniversalAdditionalCameraData>();

            var demo = new GameObject("Nav Sample").AddComponent<NavDemo>();
            demo.buildOnStart = true;
            Selection.activeGameObject = demo.gameObject;
            string folder = AgesPaths.Ensure(AgesPaths.Shared("Nav"));
            EditorSceneManager.SaveScene(scene, AgesPaths.Unique(folder, "NavSample", "unity"));
            Debug.Log("[ages] Navigation sample scene created. Press Play: two teams cross the yard; at 10 s the +z gap closes and agents re-plan.");
        }
    }
}
