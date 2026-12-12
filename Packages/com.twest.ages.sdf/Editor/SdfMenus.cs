// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Sdf.Editor
{
    static class SdfMenus
    {
        public const string WorldMenu = "GameObject/AGES/Distance Fields/World";
        const string AssetFolder = "Assets";

        [MenuItem(WorldMenu, priority = 10)]
        static void CreateWorld()
        {
            var go = new GameObject("Distance Field World");
            go.AddComponent<SdfWorld>();
            Undo.RegisterCreatedObjectUndo(go, "Create distance field world");
            Selection.activeGameObject = go;
        }

        /// <summary>Adds an occluder to each selected mesh, creating and baking assets as needed.</summary>
        [MenuItem("Tools/AGES/Distance Fields/Add Occluders To Selection")]
        static void AddOccluders()
        {
            foreach (var root in Selection.gameObjects)
                foreach (var filter in root.GetComponentsInChildren<MeshFilter>())
                {
                    if (filter.sharedMesh == null || filter.TryGetComponent<SdfOccluder>(out _)) continue;
                    var asset = AssetFor(filter.sharedMesh);
                    var occluder = Undo.AddComponent<SdfOccluder>(filter.gameObject);
                    occluder.Asset = asset;
                    occluder.isStatic = filter.gameObject.isStatic;
                    EditorUtility.SetDirty(occluder);
                }
        }

        [MenuItem("CONTEXT/Mesh/Create Mesh Distance Field")]
        static void CreateFromMesh(MenuCommand command) => EditorGUIUtility.PingObject(AssetFor((Mesh)command.context));

        /// <summary>The asset that bakes `mesh`, created (next to the mesh, if it is a project asset) when missing.</summary>
        public static SdfMeshAsset AssetFor(Mesh mesh)
        {
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(SdfMeshAsset)))
            {
                var found = AssetDatabase.LoadAssetAtPath<SdfMeshAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (found != null && found.SourceMesh == mesh) return found;
            }
            string meshPath = AssetDatabase.GetAssetPath(mesh);
            string folder = meshPath.StartsWith(AssetFolder + "/")
                ? System.IO.Path.GetDirectoryName(meshPath).Replace('\\', '/') : AssetFolder;
            string name = string.IsNullOrEmpty(mesh.name) ? "Mesh" : mesh.name.Replace('/', '_');
            var asset = ScriptableObject.CreateInstance<SdfMeshAsset>();
            asset.SourceMesh = mesh;
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name} Distance Field.asset"));
            SdfBaker.Enqueue(asset);
            return asset;
        }
    }
}
