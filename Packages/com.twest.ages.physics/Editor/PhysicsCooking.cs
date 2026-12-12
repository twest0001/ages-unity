// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Physics.EditorTools
{
    /// <summary>Creates and refreshes cooked geometry assets.</summary>
    public static class PhysicsCooking
    {
        /// <summary>Where new cooked geometry goes: Assets/AGES/Physics (the shared root is a project setting).</summary>
        public static string Folder => AgesPaths.Shared("Physics");

        public static bool TryInfo(AgesGeometryAsset asset, out AgesPhysGeometryInfo info)
        {
            info = default;
            if (!asset.IsCooked) return false;
            try
            {
                PhysSystem.Open();
                ulong id = asset.GeometryId;
                PhysSystem.EnsureGeometry(id, asset.Blob);
                info = PhysSystem.GeometryInfo(id);
                return true;
            }
            catch (System.Exception e)
            {
                Debug.LogWarning($"[ages:phys] {asset.name}: {e.Message}", asset);
                return false;
            }
        }

        /// <summary>Makes, cooks, saves and assigns a geometry asset for a collider (undoable assignment).</summary>
        public static AgesGeometryAsset CreateAssetFor(AgesCollider collider)
        {
            var asset = ScriptableObject.CreateInstance<AgesGeometryAsset>();
            string source;
            switch (collider)
            {
                case AgesConvexCollider c:
                    asset.kind = AgesGeometryKind.Convex;
                    asset.sourceMesh = c.mesh;
                    asset.margin = c.margin;
                    source = c.mesh != null ? c.mesh.name : null;
                    break;
                case AgesMeshCollider c:
                    asset.kind = AgesGeometryKind.Mesh;
                    asset.sourceMesh = c.mesh;
                    source = c.mesh != null ? c.mesh.name : null;
                    break;
                case AgesTerrainCollider c:
                    asset.kind = AgesGeometryKind.HeightField;
                    asset.sourceTerrain = c.terrain;
                    source = c.terrain != null ? c.terrain.name : null;
                    break;
                default: return null;
            }
            if (source == null) return null;
            string path = AgesPaths.Unique(Folder, $"{Sanitize(source)}_{asset.kind}");
            AssetDatabase.CreateAsset(asset, path);
            asset.Cook();
            AssetDatabase.SaveAssetIfDirty(asset);
            var so = new SerializedObject(collider);
            so.FindProperty("cooked").objectReferenceValue = asset;
            so.ApplyModifiedProperties();
            return asset;
        }

        static string Sanitize(string name) => string.Concat(name.Split(Path.GetInvalidFileNameChars()));

        [MenuItem("Tools/AGES/Physics/Cook All")]
        public static void CookAll()
        {
            int cooked = 0, failed = 0, current = 0;
            var assets = PhysicsValidation.Assets<AgesGeometryAsset>().ToList();
            int progress = Progress.Start("Cooking AGES physics geometry");
            try
            {
                for (int i = 0; i < assets.Count; i++)
                {
                    Progress.Report(progress, (float)i / assets.Count, assets[i].name);
                    if (!assets[i].IsStale) { current++; continue; }
                    if (assets[i].Cook()) cooked++;
                    else failed++;
                    AssetDatabase.SaveAssetIfDirty(assets[i]);
                }
            }
            finally { Progress.Finish(progress); }
            Debug.Log($"[ages:phys] Cook All: {cooked} cooked, {current} already current, {failed} failed");
        }

        [MenuItem("Tools/AGES/Physics/Validate All")]
        public static void ValidateAll()
        {
            var issues = PhysicsValidation.ValidateAll();
            foreach (var i in issues)
            {
                if (i.Severity == AgesSeverity.Error) Debug.LogError("[ages:phys] " + i.Message, i.Context);
                else if (i.Severity == AgesSeverity.Warning) Debug.LogWarning("[ages:phys] " + i.Message, i.Context);
            }
            Debug.Log($"[ages:phys] Validate All: {issues.Count(i => i.Severity == AgesSeverity.Error)} errors, " +
                      $"{issues.Count(i => i.Severity == AgesSeverity.Warning)} warnings");
        }
    }

    /// <summary>Re-cooks geometry assets when a mesh or terrain they came from is imported or saved.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed class PhysicsCookPostprocessor : AssetPostprocessor
    {
        static readonly HashSet<string> s_Changed = new HashSet<string>();

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            foreach (var path in imported)
            {
                if (path.EndsWith(".cs") || path.EndsWith("_Convex.asset") || path.EndsWith("_Mesh.asset")) continue;
                var type = AssetDatabase.GetMainAssetTypeAtPath(path);
                if (type == typeof(Mesh) || type == typeof(TerrainData) || type == typeof(GameObject)) s_Changed.Add(path);
            }
            if (s_Changed.Count > 0) Queue.Add("find", Recook);
        }

        /// <summary>Waits until imports stop; one item finds the affected assets, then one item cooks each.</summary>
        public static readonly Ages.EditorKit.AgesWorkQueue Queue = new Ages.EditorKit.AgesWorkQueue("Cook physics geometry");

        static void Recook()
        {
            if (s_Changed.Count == 0) return;
            var changed = new HashSet<string>(s_Changed);
            s_Changed.Clear();
            foreach (var found in PhysicsValidation.Assets<AgesGeometryAsset>())
            {
                var asset = found;
                Object source = asset.kind == AgesGeometryKind.HeightField ? (Object)asset.sourceTerrain : asset.sourceMesh;
                if (source == null || !changed.Contains(AssetDatabase.GetAssetPath(source))) continue;
                Queue.Add(AssetDatabase.GetAssetPath(asset), () =>
                {
                    if (asset == null) return;
                    GeometryCache.Invalidate(source);
                    if (!asset.IsStale) return;
                    if (!asset.Cook()) Debug.LogError($"[ages:phys] re-cook of '{asset.name}' failed: {asset.CookError}", asset);
                    AssetDatabase.SaveAssetIfDirty(asset);
                });
            }
        }
    }
}
