// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Gi.Editor
{
    internal static class AgesGiMenus
    {
        [MenuItem("GameObject/AGES/Dynamic Global Illumination/GI World", false, 10)]
        public static void CreateWorld()
        {
            Selection.activeGameObject = CreateWorldObject().gameObject;
        }

        /// <summary>A GI World with automatic objects on, so every mesh in the scene takes part without further steps.</summary>
        public static AgesGIWorld CreateWorldObject()
        {
            var go = new GameObject("GI World");
            AgesUndo.Created(go, "Create GI World");
            var world = go.AddComponent<AgesGIWorld>();
            world.AutomaticObjects = true;
            return world;
        }

        /// <summary>Adds a GI Object to every mesh renderer of the open scenes. For worlds with automatic objects off.</summary>
        [MenuItem("Tools/AGES/Dynamic Global Illumination/Add All Scene Meshes")]
        public static int AddSceneMeshes()
        {
            int added = 0;
            using (AgesUndo.Group("Add GI Objects"))
                foreach (var renderer in AgesFixes.FindAllInScene<MeshRenderer>())
                {
                    var go = renderer.gameObject;
                    if (go.GetComponent<AgesGIObject>() != null || go.GetComponent<MeshFilter>()?.sharedMesh == null) continue;
                    Undo.AddComponent<AgesGIObject>(go);
                    added++;
                }
            Debug.Log($"[ages:gi] added GI Object to {added} renderer(s)");
            return added;
        }

        /// <summary>Turns automatic objects on for a world (Undo recorded).</summary>
        public static void EnableAutomatic(AgesGIWorld world)
        {
            var so = new SerializedObject(world);
            so.FindProperty("automaticObjects").boolValue = true;
            so.ApplyModifiedProperties();
        }

        [MenuItem("Tools/AGES/Dynamic Global Illumination/Set Up All Scenes")]
        public static void SetUpAllScenes() => AgesGiScenesWindow.Open();

        [MenuItem("Tools/AGES/Dynamic Global Illumination/Add Selection")]
        static void AddSelection()
        {
            using var group = AgesUndo.Group("Add GI Objects");
            int added = 0;
            foreach (var root in Selection.gameObjects)
                foreach (var renderer in root.GetComponentsInChildren<MeshRenderer>(true))
                {
                    var go = renderer.gameObject;
                    if (go.GetComponent<AgesGIObject>() != null || go.GetComponent<MeshFilter>() == null) continue;
                    Undo.AddComponent<AgesGIObject>(go);
                    added++;
                }
            Debug.Log($"[ages:gi] added GI Object to {added} renderer(s)");
        }

        [MenuItem("Tools/AGES/Dynamic Global Illumination/Add Selection", true)]
        static bool CanAddSelection() => Selection.gameObjects.Length > 0;

        /// <summary>Creates and bakes a card set beside the mesh's asset and assigns it.</summary>
        public static AgesGICardSet CreateCardSet(AgesGIObject obj)
        {
            var mesh = obj.Mesh;
            if (mesh == null) return null;
            string folder = AgesPaths.ForObject(obj, "GI");
            var set = ScriptableObject.CreateInstance<AgesGICardSet>();
            set.mesh = mesh;
            set.twoSided = obj.twoSided;
            if (!set.Bake(out string error))
            {
                Debug.LogError($"[ages:gi] {mesh.name}: {error}", obj);
                Object.DestroyImmediate(set);
                return null;
            }
            AgesPaths.Create(set, folder, $"{mesh.name} GI Cards");
            AgesUndo.Record(obj, "Assign GI Card Set");
            obj.cardSet = set;
            AgesUndo.Changed(obj);
            return set;
        }
    }
}
