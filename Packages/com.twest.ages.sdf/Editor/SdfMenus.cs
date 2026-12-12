// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Sdf.Editor
{
    public static class SdfMenus
    {
        public const string WorldMenu = "GameObject/AGES/Distance Fields/World";

        [MenuItem(WorldMenu, priority = 10)]
        static void CreateWorld()
        {
            Selection.activeGameObject = EnsureWorld(true).gameObject;
        }

        /// <summary>The distance field world of the open scenes; created (automatic occluders on) when there is none.</summary>
        public static SdfWorld EnsureWorld(bool forceNew = false)
        {
            var world = forceNew ? null : Object.FindAnyObjectByType<SdfWorld>(FindObjectsInactive.Include);
            if (world != null) return world;
            var go = new GameObject("Distance Field World");
            world = go.AddComponent<SdfWorld>();
            world.AutomaticOccluders = true;
            Undo.RegisterCreatedObjectUndo(go, "Create distance field world");
            return world;
        }

        /// <summary>Adds an occluder to each selected mesh, creating and baking assets as needed.</summary>
        [MenuItem("Tools/AGES/Distance Fields/Add Occluders To Selection")]
        static void AddOccluders()
        {
            using (Ages.EditorKit.AgesUndo.Group("Add distance field occluders"))
                foreach (var root in Selection.gameObjects)
                    foreach (var filter in root.GetComponentsInChildren<MeshFilter>())
                        AddOccluder(filter);
        }

        /// <summary>Adds occluders to every static mesh of the open scenes.</summary>
        public static int AddOccluders(SdfWorld world) => SdfAutoOccluders.SyncAll();

        /// <summary>Adds an occluder (and creates and bakes its distance field asset) to a mesh object, unless it has one.</summary>
        public static SdfOccluder AddOccluder(MeshFilter filter)
        {
            if (filter == null || filter.sharedMesh == null || filter.TryGetComponent<SdfOccluder>(out _)) return null;
            var asset = AssetFor(filter.sharedMesh);
            var occluder = Undo.AddComponent<SdfOccluder>(filter.gameObject);
            occluder.Asset = asset;
            occluder.isStatic = filter.gameObject.isStatic;
            EditorUtility.SetDirty(occluder);
            return occluder;
        }

        [MenuItem("CONTEXT/Mesh/AGES/Create Mesh Distance Field")]
        static void CreateFromMesh(MenuCommand command) => EditorGUIUtility.PingObject(AssetFor((Mesh)command.context));

        /// <summary>The asset that bakes `mesh`, created (next to the mesh, if it is a project asset) when missing.</summary>
        public static SdfMeshAsset AssetFor(Mesh mesh)
        {
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(SdfMeshAsset)))
            {
                var found = AssetDatabase.LoadAssetAtPath<SdfMeshAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (found != null && found.SourceMesh == mesh) return found;
            }
            string folder = Ages.EditorKit.AgesPaths.Shared("Distance Fields");
            Ages.EditorKit.AgesPaths.Ensure(folder);
            string name = string.IsNullOrEmpty(mesh.name) ? "Mesh" : mesh.name.Replace('/', '_');
            var asset = ScriptableObject.CreateInstance<SdfMeshAsset>();
            asset.SourceMesh = mesh;
            AssetDatabase.CreateAsset(asset, AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name} Distance Field.asset"));
            SdfBaker.Enqueue(asset);
            return asset;
        }
    }
}
