// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Gi.Editor
{
    internal static class AgesGiMenus
    {
        [MenuItem("GameObject/AGES/Global Illumination/GI World", false, 10)]
        public static void CreateWorld()
        {
            var go = new GameObject("GI World");
            AgesUndo.Created(go, "Create GI World");
            go.AddComponent<AgesGIWorld>();
            Selection.activeGameObject = go;
        }

        [MenuItem("Tools/AGES/Global Illumination/Add Selection")]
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

        [MenuItem("Tools/AGES/Global Illumination/Add Selection", true)]
        static bool CanAddSelection() => Selection.gameObjects.Length > 0;

        /// <summary>Creates and bakes a card set beside the mesh's asset and assigns it.</summary>
        public static AgesGICardSet CreateCardSet(AgesGIObject obj)
        {
            var mesh = obj.Mesh;
            if (mesh == null) return null;
            string source = AssetDatabase.GetAssetPath(mesh);
            string folder = source.StartsWith("Assets/") ? Path.GetDirectoryName(source) : "Assets";
            var set = ScriptableObject.CreateInstance<AgesGICardSet>();
            set.mesh = mesh;
            set.twoSided = obj.twoSided;
            if (!set.Bake(out string error))
            {
                Debug.LogError($"[ages:gi] {mesh.name}: {error}", obj);
                Object.DestroyImmediate(set);
                return null;
            }
            string path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{mesh.name} GI Cards.asset");
            AssetDatabase.CreateAsset(set, path);
            AgesUndo.Record(obj, "Assign GI Card Set");
            obj.cardSet = set;
            AgesUndo.Changed(obj);
            return set;
        }
    }
}
