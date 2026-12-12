// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.Hair
{
    /// <summary>Builds the sample scene: a mannequin head with long hair that shakes, tilts, stands in wind and meets a ball.</summary>
    public static class HairSampleScene
    {
        [MenuItem("Tools/AGES/Hair/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            // The demo builds its own camera, light, head and hair when Play starts.
            var demo = new GameObject("Hair Demo").AddComponent<HairDemo>();
            Selection.activeGameObject = demo.gameObject;
            string folder = AgesPaths.Ensure(AgesPaths.Shared("Hair"));
            EditorSceneManager.SaveScene(scene, AgesPaths.Unique(folder, "HairSample", "unity"));
            Debug.Log("[ages] Hair sample scene created. Press Play: the hair loops through a 30 s routine of shaking, tilting, wind and a ball.");
        }
    }
}
