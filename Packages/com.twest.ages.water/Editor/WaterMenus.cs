// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Water.Editor
{
    static class WaterMenus
    {
        public static AgesWaterManager EnsureManager()
        {
            var existing = Object.FindAnyObjectByType<AgesWaterManager>();
            if (existing != null) return existing;
            var go = new GameObject("Water Manager");
            AgesUndo.Created(go, "Create Water Manager");
            return Undo.AddComponent<AgesWaterManager>(go);
        }

        /// <summary>The component that draws the water; it lives on the manager's object.</summary>
        public static AgesWaterSurface EnsureSurface()
        {
            var existing = Object.FindAnyObjectByType<AgesWaterSurface>();
            if (existing != null) return existing;
            var manager = EnsureManager();
            return Undo.AddComponent<AgesWaterSurface>(manager.gameObject);
        }

        static GameObject Create(string name, MenuCommand command)
        {
            EnsureManager();
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            if (go.transform.parent == null && SceneView.lastActiveSceneView != null)
            {
                var pivot = SceneView.lastActiveSceneView.pivot;
                go.transform.position = new Vector3(pivot.x, 0f, pivot.z);
            }
            AgesUndo.Created(go, "Create " + name);
            Selection.activeGameObject = go;
            return go;
        }

        static void Volume<T>(string name, MenuCommand command) where T : AgesWaterVolume
        {
            EnsureSurface();
            var volume = Undo.AddComponent<T>(Create(name, command));
            // Reset has run: the default outline is there.
            volume.MarkDirty();
        }

        [MenuItem("GameObject/AGES/Water/Ocean", false, 10)]
        static void Ocean(MenuCommand command) => Volume<AgesOcean>("Ocean", command);

        [MenuItem("GameObject/AGES/Water/Lake", false, 10)]
        static void Lake(MenuCommand command) => Volume<AgesLake>("Lake", command);

        [MenuItem("GameObject/AGES/Water/River", false, 10)]
        static void River(MenuCommand command) => Volume<AgesRiver>("River", command);

        [MenuItem("GameObject/AGES/Water/Exclusion Box", false, 10)]
        static void Exclusion(MenuCommand command) => Undo.AddComponent<AgesWaterExclusionBox>(Create("Water Exclusion", command));

        [MenuItem("GameObject/AGES/Water/Floating Box", false, 10)]
        static void FloatingBox(MenuCommand command)
        {
            EnsureManager();
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = "Floating Box";
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            if (go.transform.parent == null && SceneView.lastActiveSceneView != null)
                go.transform.position = SceneView.lastActiveSceneView.pivot;
            AgesUndo.Created(go, "Create Floating Box");
            Undo.AddComponent<Rigidbody>(go).mass = 15f; // pontoon weights sum to 1, so all four give one sphere (~270 N)
            var buoyancy = Undo.AddComponent<AgesBuoyancy>(go);
            WaterValidation.SpreadPontoons(buoyancy);
            Selection.activeGameObject = go;
        }
    }
}
