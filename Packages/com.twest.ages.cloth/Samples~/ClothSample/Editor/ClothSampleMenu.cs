// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Cloth.Samples
{
    /// <summary>Builds the sample scene: a camera, a light and an object that carries <see cref="ClothSampleScene"/>.</summary>
    public static class ClothSampleMenu
    {
        [MenuItem("Tools/AGES/Cloth/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            new GameObject("Cloth Sample").AddComponent<ClothSampleScene>();
            Debug.Log("[ages] Cloth sample scene created. Press Play; the buttons switch between the six samples.");
        }
    }
}
