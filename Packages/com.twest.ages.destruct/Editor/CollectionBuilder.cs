// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.Destruct.Editor
{
    /// <summary>
    /// Builds collections in the editor: one asset (with undo), every collection in
    /// folders, or new collections from prefabs. The fracture itself is
    /// <see cref="DestructCollectionBuild"/>, which also works in a player.
    /// </summary>
    public static class CollectionBuilder
    {
        public static void Build(DestructCollectionAsset asset)
        {
            int progress = Progress.Start("Fracture " + asset.name, null, Progress.Options.Synchronous);
            try
            {
                var result = DestructCollectionBuild.Run(asset, (f, step) => Progress.Report(progress, f, step));
                Store(asset, result);
            }
            finally
            {
                Progress.Remove(progress);
            }
        }

        static void Store(DestructCollectionAsset asset, DestructCollectionBuild.Result result)
        {
            Undo.RecordObject(asset, "Fracture");
            var old = asset.renderMesh;
            asset.renderMesh = null;
            if (old != null)
            {
                if (AssetDatabase.Contains(old)) Undo.DestroyObjectImmediate(old);
                else UnityEngine.Object.DestroyImmediate(old);
            }
            result.renderMesh.name = asset.name + " Pieces";
            DestructCollectionBuild.Apply(asset, result);
            if (AssetDatabase.Contains(asset)) AssetDatabase.AddObjectToAsset(result.renderMesh, asset);
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssetIfDirty(asset);
        }

        /// <summary>Rebuilds every collection under `folders` (all of Assets when empty). Returns the failures.</summary>
        public static List<string> BuildAll(params string[] folders)
        {
            var failed = new List<string>();
            var guids = AssetDatabase.FindAssets("t:" + nameof(DestructCollectionAsset),
                                                 folders != null && folders.Length > 0 ? folders : new[] { "Assets" });
            try
            {
                for (int i = 0; i < guids.Length; i++)
                {
                    var path = AssetDatabase.GUIDToAssetPath(guids[i]);
                    if (EditorUtility.DisplayCancelableProgressBar("Fracture collections", path, i / (float)guids.Length)) break;
                    var asset = AssetDatabase.LoadAssetAtPath<DestructCollectionAsset>(path);
                    if (asset == null || asset.sourceMesh == null) continue;
                    try { Build(asset); }
                    catch (Exception e)
                    {
                        failed.Add($"{path}: {e.Message}");
                        Debug.LogException(e, asset);
                    }
                }
            }
            finally
            {
                EditorUtility.ClearProgressBar();
            }
            Debug.Log($"[ages:destruct] Built {guids.Length - failed.Count} of {guids.Length} collections.");
            return failed;
        }

        /// <summary>
        /// A collection for each prefab: its first mesh is the source and every other
        /// MeshFilter becomes a part (placed relative to the first), with their
        /// renderers' materials. Steps come from `template` (copied) or one Voronoi
        /// step. Saved next to each prefab, or in `outFolder`. Returns the assets made.
        /// </summary>
        public static List<DestructCollectionAsset> FromPrefabs(IEnumerable<GameObject> prefabs, DestructCollectionAsset template = null,
                                                                string outFolder = null, bool build = true)
        {
            var made = new List<DestructCollectionAsset>();
            foreach (var prefab in prefabs)
            {
                if (prefab == null) continue;
                var filters = prefab.GetComponentsInChildren<MeshFilter>(true);
                if (filters.Length == 0 || filters[0].sharedMesh == null)
                {
                    Debug.LogWarning($"[ages:destruct] {prefab.name}: no mesh to fracture.", prefab);
                    continue;
                }
                var asset = ScriptableObject.CreateInstance<DestructCollectionAsset>();
                if (template != null)
                {
                    asset.recipe = JsonUtility.FromJson<FractureRecipe>(JsonUtility.ToJson(template.recipe));
                    asset.settings = JsonUtility.FromJson<DestructCookSettings>(JsonUtility.ToJson(template.settings));
                    asset.interiorMaterial = template.interiorMaterial;
                    asset.material = template.material;
                }
                var first = filters[0];
                asset.sourceMesh = first.sharedMesh;
                var firstRenderer = first.GetComponent<MeshRenderer>();
                if (firstRenderer != null && firstRenderer.sharedMaterials.Length > 0)
                {
                    asset.materials = firstRenderer.sharedMaterials;
                    if (asset.material == null) asset.material = asset.materials[0];
                }
                var toSource = first.transform.worldToLocalMatrix;
                for (int i = 1; i < filters.Length; i++)
                {
                    if (filters[i].sharedMesh == null) continue;
                    var m = toSource * filters[i].transform.localToWorldMatrix;
                    var renderer = filters[i].GetComponent<MeshRenderer>();
                    asset.parts.Add(new DestructSourcePart
                    {
                        mesh = filters[i].sharedMesh,
                        position = m.GetColumn(3),
                        rotation = m.rotation,
                        scale = m.lossyScale,
                        materials = renderer != null ? renderer.sharedMaterials : Array.Empty<Material>(),
                    });
                }
                var prefabPath = AssetDatabase.GetAssetPath(prefab);
                var folder = !string.IsNullOrEmpty(outFolder) ? outFolder
                           : !string.IsNullOrEmpty(prefabPath) ? Path.GetDirectoryName(prefabPath).Replace('\\', '/') : "Assets";
                var path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{prefab.name} Collection.asset");
                asset.name = Path.GetFileNameWithoutExtension(path);
                AssetDatabase.CreateAsset(asset, path);
                if (build)
                {
                    try { Build(asset); }
                    catch (Exception e) { Debug.LogException(e, asset); }
                }
                made.Add(asset);
            }
            AssetDatabase.SaveAssets();
            return made;
        }

        [MenuItem("Assets/AGES/Destruction/Fracture All Collections In Folder")]
        static void BuildSelectedFolders()
        {
            var folders = new List<string>();
            foreach (var o in Selection.GetFiltered<UnityEngine.Object>(SelectionMode.Assets))
            {
                var path = AssetDatabase.GetAssetPath(o);
                if (AssetDatabase.IsValidFolder(path)) folders.Add(path);
            }
            var failed = BuildAll(folders.ToArray());
            foreach (var f in failed) Debug.LogError("[ages:destruct] " + f);
        }

        [MenuItem("Assets/AGES/Destruction/Make Collections From Selected Prefabs")]
        static void FromSelectedPrefabs()
        {
            var prefabs = new List<GameObject>();
            DestructCollectionAsset template = null;
            foreach (var o in Selection.objects)
            {
                if (o is GameObject g) prefabs.Add(g);
                else if (o is DestructCollectionAsset c) template = c;
            }
            var made = FromPrefabs(prefabs, template);
            Selection.objects = made.ToArray();
        }

        /// <summary>
        /// For -executeMethod: rebuilds collections, then exits with 1 on any failure.
        /// Folders come after "-agesFolders" (comma separated); none means all of Assets.
        /// </summary>
        public static void BuildAllBatch()
        {
            var args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, "-agesFolders");
            var folders = at >= 0 && at + 1 < args.Length ? args[at + 1].Split(',', StringSplitOptions.RemoveEmptyEntries) : Array.Empty<string>();
            var failed = BuildAll(folders);
            foreach (var f in failed) Debug.LogError("[ages:destruct] " + f);
            if (Application.isBatchMode) EditorApplication.Exit(failed.Count == 0 ? 0 : 1);
        }
    }
}
