// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Geometry.EditorTools
{
    /// <summary>
    /// Applies the project's GeometryImportRules to imported models: a recipe on every
    /// static mesh and optionally an LODGroup. A mesh whose operations fail is left as
    /// the importer made it. Skinned and blend-shape meshes are not touched.
    /// </summary>
    internal sealed class GeometryPostprocessor : AssetPostprocessor
    {
        public const string DefaultRulesPath = "Assets/Settings/GeometryImportRules.asset";

        public override uint GetVersion() => 3;
        public override int GetPostprocessOrder() => 100;

        public static GeometryImportRules FindRules(out string path)
        {
            path = DefaultRulesPath;
            var rules = AssetDatabase.LoadAssetAtPath<GeometryImportRules>(path);
            if (rules != null) return rules;
            path = AssetDatabase.FindAssets("t:" + nameof(GeometryImportRules))
                .Select(AssetDatabase.GUIDToAssetPath).OrderBy(p => p, System.StringComparer.Ordinal).FirstOrDefault();
            return path == null ? null : AssetDatabase.LoadAssetAtPath<GeometryImportRules>(path);
        }

        public static string[] LabelsOf(string assetPath) => AssetDatabase.GetLabels(AssetDatabase.GUIDFromAssetPath(assetPath));

        /// <summary>
        /// Puts the result into the imported mesh. With Read/Write off that mesh refuses
        /// every vertex write during import; copying the serialized data does not.
        /// </summary>
        static void Overwrite(Mesh target, AgesMesh source)
        {
            var result = source.ToMesh();
            result.name = target.name;
            SetReadable(result, target.isReadable);
            EditorUtility.CopySerialized(result, target);
            Object.DestroyImmediate(result);
        }

        /// <summary>New meshes follow the model's Read/Write setting.</summary>
        static void SetReadable(Mesh mesh, bool readable)
        {
            var serialized = new SerializedObject(mesh);
            serialized.FindProperty("m_IsReadable").boolValue = readable;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        void OnPostprocessModel(GameObject root)
        {
            var rules = FindRules(out string rulesPath);
            if (rules == null) return;
            context.DependsOnArtifact(rulesPath);
            var rule = rules.Match(assetPath, LabelsOf(assetPath));
            if (rule == null) return;
            if (rule.recipe != null) context.DependsOnArtifact(AssetDatabase.GetAssetPath(rule.recipe));
            bool lods = rule.lods != null && rule.lods.Count > 0;
            if (rule.recipe == null && !lods) return;

            var users = new Dictionary<Mesh, List<MeshFilter>>();
            foreach (var filter in root.GetComponentsInChildren<MeshFilter>(true))
            {
                var mesh = filter.sharedMesh;
                if (mesh == null || mesh.blendShapeCount > 0) continue;
                if (!users.TryGetValue(mesh, out var list)) users.Add(mesh, list = new List<MeshFilter>());
                list.Add(filter);
            }

            int index = 0;
            foreach (var pair in users)
            {
                var mesh = pair.Key;
                using (var work = new AgesMesh(MeshOwner.Editor))
                {
                    var report = work.SetMesh(mesh, rule.importOptions);
                    if (report.Succeeded && rule.recipe != null)
                    {
                        report = rule.recipe.Apply(work);
                        if (report.Succeeded) Overwrite(mesh, work);
                    }
                    if (!report.Succeeded)
                    {
                        context.LogImportWarning($"AGES Geometry rule '{rule.name}', mesh '{mesh.name}': {report}. " +
                                                 "The mesh is as imported.");
                        continue;
                    }
                    if (!lods) continue;
                    var levels = GeometryLods.Generate(work, rule.lods, mesh.name, out var reports);
                    var meshes = new List<Mesh>();
                    var heights = new List<float>();
                    for (int i = 0; i < levels.Length; i++)
                    {
                        if (levels[i] == null)
                        {
                            context.LogImportWarning($"AGES Geometry: LOD {i + 1} of '{mesh.name}' failed: {reports[i]}");
                            continue;
                        }
                        SetReadable(levels[i], ((ModelImporter)assetImporter).isReadable);
                        context.AddObjectToAsset($"ages-lod-{index}-{i + 1}", levels[i]);
                        meshes.Add(levels[i]);
                        heights.Add(rule.lods[i].screenHeight);
                    }
                    index++;
                    if (meshes.Count == 0) continue;
                    foreach (var filter in pair.Value)
                    {
                        var go = filter.gameObject;
                        // A model that brings its own LODs keeps them.
                        if (go.GetComponentInParent<LODGroup>(true) != null || !go.TryGetComponent<MeshRenderer>(out var renderer))
                            continue;
                        var group = go.AddComponent<LODGroup>();
                        group.SetLODs(LodAssembly.Make(go, renderer, meshes, heights));
                        group.RecalculateBounds();
                    }
                }
            }
        }
    }
}
