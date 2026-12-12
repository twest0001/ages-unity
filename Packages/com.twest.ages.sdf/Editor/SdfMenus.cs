// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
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
            BeginBatch();
            AssetDatabase.StartAssetEditing();
            try
            {
                using (Ages.EditorKit.AgesUndo.Group("Add distance field occluders"))
                    foreach (var root in Selection.gameObjects)
                        foreach (var filter in root.GetComponentsInChildren<MeshFilter>())
                            AddOccluder(filter);
            }
            finally
            {
                AssetDatabase.StopAssetEditing();
                ReleaseIndex();
            }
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

        // One index per batch: asset lookup by mesh identity, not by a search of the whole project for every object.
        static Dictionary<string, SdfMeshAsset> s_Index;
        static readonly HashSet<string> s_Used = new HashSet<string>();

        /// <summary>Drops the lookup index; call when a batch of <see cref="AssetFor"/> calls is over.</summary>
        public static void ReleaseIndex()
        {
            s_Index = null;
            s_Folder = null;
            s_Used.Clear();
        }

        static string s_Folder; // IsValidFolder is false for a folder made inside an asset-editing batch, so ask once per batch

        /// <summary>Starts a batch of <see cref="AssetFor"/> calls that share one index (expires after 5 idle seconds).</summary>
        public static void BeginBatch()
        {
            if (s_Index != null && EditorApplication.timeSinceStartup - s_LastUse > 5) ReleaseIndex();
            if (s_Index == null) s_Index = BuildIndex();
            s_LastUse = EditorApplication.timeSinceStartup;
        }

        static double s_LastUse;

        // Meshes of the same name, size and bounds share one field (an imported model often holds copies of a mesh).
        static string Signature(Mesh m) =>
            $"{m.name}|{m.vertexCount}|{m.subMeshCount}|{m.bounds.center.ToString("F4")}|{m.bounds.size.ToString("F4")}";

        static Dictionary<string, SdfMeshAsset> BuildIndex()
        {
            var index = new Dictionary<string, SdfMeshAsset>();
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(SdfMeshAsset)))
            {
                var found = AssetDatabase.LoadAssetAtPath<SdfMeshAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (found != null && found.SourceMesh != null) index.TryAdd(Signature(found.SourceMesh), found);
            }
            return index;
        }

        /// <summary>The asset that bakes `mesh`, created (next to the mesh, if it is a project asset) when missing. One asset per mesh, however many objects use it.</summary>
        public static SdfMeshAsset AssetFor(Mesh mesh)
        {
            bool own = s_Index == null;
            if (own) s_Index = BuildIndex();
            s_LastUse = EditorApplication.timeSinceStartup;
            try
            {
                string key = Signature(mesh);
                if (s_Index.TryGetValue(key, out var existing) && existing != null) return existing;
                string folder = Ages.EditorKit.AgesPaths.Shared("Distance Fields");
                if (s_Folder != folder) { Ages.EditorKit.AgesPaths.Ensure(folder); s_Folder = folder; }
                string name = string.IsNullOrEmpty(mesh.name) ? "Mesh" : mesh.name.Replace('/', '_');
                string path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name} Distance Field.asset");
                for (int n = 1; !s_Used.Add(path); n++) // asset creation may be deferred (asset-editing batch)
                    path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{name} Distance Field {n}.asset");
                var asset = ScriptableObject.CreateInstance<SdfMeshAsset>();
                asset.SourceMesh = mesh;
                AssetDatabase.CreateAsset(asset, path);
                s_Index[key] = asset;
                SdfBaker.Enqueue(asset);
                return asset;
            }
            finally { if (own) ReleaseIndex(); }
        }
    }
}
