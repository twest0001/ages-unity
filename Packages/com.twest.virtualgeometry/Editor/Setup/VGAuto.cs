// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace VirtualGeometry.EditorTools
{
    /// <summary>Why an object was not converted.</summary>
    public enum VGSkip { None, NoMesh, NotAsset, Skinned, Tiny, NotStatic, SeveralMaterials, AlphaTested, NoMaterial, BuildFailed }

    /// <summary>One step of a conversion: how far it is (0 to 1) and what it is doing.</summary>
    public readonly struct VGStep
    {
        public readonly float fraction;
        public readonly string text;
        public VGStep(float fraction, string text) { this.fraction = fraction; this.text = text; }
    }

    /// <summary>What a conversion did; shown in the Virtual Geometry window.</summary>
    public sealed class VGResult
    {
        public int added, updated, built, rebuilt, removed, scenes;
        public readonly Dictionary<VGSkip, int> skipped = new Dictionary<VGSkip, int>();
        public bool cancelled;

        public void Skip(VGSkip why) { skipped.TryGetValue(why, out int n); skipped[why] = n + 1; }

        public static string Describe(VGSkip s)
        {
            switch (s)
            {
                case VGSkip.Tiny: return "below the triangle threshold";
                case VGSkip.NotStatic: return "not marked Static";
                case VGSkip.Skinned: return "skinned";
                case VGSkip.SeveralMaterials: return "with several materials";
                case VGSkip.AlphaTested: return "alpha tested";
                case VGSkip.NotAsset: return "using a mesh that is not an asset";
                case VGSkip.BuildFailed: return "that failed to build";
                default: return "without a mesh or material";
            }
        }

        public string Summary()
        {
            var parts = new List<string>();
            if (added > 0) parts.Add($"{added} added");
            if (updated > 0) parts.Add($"{updated} updated");
            if (removed > 0) parts.Add($"{removed} removed");
            if (built > 0) parts.Add($"{built} mesh data built");
            if (rebuilt > 0) parts.Add($"{rebuilt} rebuilt");
            string text = parts.Count == 0 ? "Nothing to change" : string.Join(", ", parts);
            var skips = skipped.Where(k => k.Value > 0).Select(k => $"{k.Value} {Describe(k.Key)}").ToList();
            if (skips.Count > 0) text += ". Skipped: " + string.Join(", ", skips);
            if (cancelled) text += ". Cancelled";
            return text + ".";
        }
    }

    /// <summary>
    /// Automatic Virtual Geometry setup: finds the meshes that benefit, builds their data below the AGES folder, keeps it
    /// up to date, and adds or removes the Virtual Geometry Renderer on scene objects.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGAuto
    {
        /// <summary>Raise when the builder output changes without a change to the file format.</summary>
        public const int BuilderStamp = 1;

        static readonly HashSet<string> s_Queue = new HashSet<string>();

        // ---------------------------------------------------------------- eligibility

        public static int TriangleCount(Mesh mesh)
        {
            long n = 0;
            for (int i = 0; i < mesh.subMeshCount; i++)
                if (mesh.GetTopology(i) == MeshTopology.Triangles) n += mesh.GetIndexCount(i) / 3;
            return (int)Math.Min(n, int.MaxValue);
        }

        /// <summary>Null when the object can use virtual geometry, otherwise the reason it cannot.</summary>
        public static VGSkip Check(MeshFilter filter)
        {
            var go = filter.gameObject;
            var mesh = filter.sharedMesh;
            var mr = go.GetComponent<MeshRenderer>();
            if (mesh == null || mr == null) return VGSkip.NoMesh;
            if (go.GetComponent<SkinnedMeshRenderer>() != null) return VGSkip.Skinned;
            if (!IsProjectAsset(mesh)) return VGSkip.NotAsset;
            var settings = VGProjectSettings.instance;
            if (settings.staticOnly && !go.isStatic) return VGSkip.NotStatic;
            if (TriangleCount(mesh) < Mathf.Max(1, settings.minTriangles)) return VGSkip.Tiny;
            var mats = mr.sharedMaterials;
            if (mats.Length > 1) return VGSkip.SeveralMaterials;
            if (mats.Length == 0 || mats[0] == null) return VGSkip.NoMaterial;
            if (mats[0].HasProperty("_AlphaClip") && mats[0].GetFloat("_AlphaClip") > 0.5f) return VGSkip.AlphaTested;
            return VGSkip.None;
        }

        static bool IsProjectAsset(Object o)
        {
            if (o == null || !AssetDatabase.Contains(o)) return false;
            string p = AssetDatabase.GetAssetPath(o);
            return p.StartsWith("Assets/", StringComparison.Ordinal) || p.StartsWith("Packages/", StringComparison.Ordinal);
        }

        // ---------------------------------------------------------------- data files

        /// <summary>The generated .vgeo path for a mesh asset: below the AGES folder, named after the mesh and its identity.</summary>
        public static string DataPath(Mesh mesh)
        {
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(mesh, out string guid, out long id);
            string name = string.Join("_", (string.IsNullOrEmpty(mesh.name) ? "Mesh" : mesh.name).Split(Path.GetInvalidFileNameChars()));
            return $"{VGProjectSettings.DataFolder}/{name}-{guid.Substring(0, 8)}{(ulong)id:x}.vgeo";
        }

        /// <summary>Changes whenever the mesh's source file or import settings, or the builder, change.</summary>
        static string Stamp(Mesh mesh)
        {
            string source = AssetDatabase.GetAssetPath(mesh);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(mesh, out _, out long id);
            return $"vg{BuilderStamp}.{VGMeshFile.Version}.{VGConstants.ContractVersion}.{AssetDatabase.GetAssetDependencyHash(source)}.{id}";
        }

        public static bool HasData(Mesh mesh) => File.Exists(DataPath(mesh));

        /// <summary>True when the data of a mesh exists but was built from an older version of the mesh.</summary>
        public static bool IsStale(Mesh mesh)
        {
            string path = DataPath(mesh);
            if (!File.Exists(path)) return false;
            var importer = AssetImporter.GetAtPath(path);
            return importer == null || importer.userData != Stamp(mesh);
        }

        /// <summary>Builds the mesh's data when it is missing or stale. Returns the asset, or null when the build failed.</summary>
        public static VGMeshAsset EnsureData(Mesh mesh, VGResult result = null)
        {
            string path = DataPath(mesh);
            bool exists = File.Exists(path);
            if (exists && !IsStale(mesh))
            {
                var current = AssetDatabase.LoadAssetAtPath<VGMeshAsset>(path);
                if (current != null) return current;
            }
            try
            {
                AgesPaths.Ensure(VGProjectSettings.DataFolder);
                VGMeshBuilder.BuildToFile(mesh, path);
                var importer = AssetImporter.GetAtPath(path);
                if (importer != null)
                {
                    importer.userData = Stamp(mesh);
                    importer.SaveAndReimport();
                }
                if (result != null) { if (exists) result.rebuilt++; else result.built++; }
                return AssetDatabase.LoadAssetAtPath<VGMeshAsset>(path);
            }
            catch (Exception e)
            {
                Debug.LogWarning($"[ages:vg] Could not build virtual geometry for '{mesh.name}': {e.Message}");
                return null;
            }
        }

        // ---------------------------------------------------------------- model reimport

        /// <summary>The static meshes of a model file, in the order they are used.</summary>
        public static List<Mesh> MeshesOfModel(string modelPath)
        {
            var result = new List<Mesh>();
            var root = AssetDatabase.LoadAssetAtPath<GameObject>(modelPath);
            if (root == null) return result;
            foreach (var f in root.GetComponentsInChildren<MeshFilter>(true))
                if (f.sharedMesh != null && f.GetComponent<SkinnedMeshRenderer>() == null && !result.Contains(f.sharedMesh))
                    result.Add(f.sharedMesh);
            return result;
        }

        /// <summary>Called after a model was imported; the data is rebuilt a moment later, outside the import.</summary>
        public static void QueueModel(string modelPath)
        {
            if (!VGImportFlag.IsEnabled(modelPath) && !AnyData(modelPath)) return;
            s_Queue.Add(modelPath);
            EditorApplication.delayCall -= RefreshQueued;
            EditorApplication.delayCall += RefreshQueued;
        }

        static bool AnyData(string modelPath)
        {
            var root = AssetDatabase.LoadAssetAtPath<GameObject>(modelPath);
            if (root == null) return false;
            foreach (var f in root.GetComponentsInChildren<MeshFilter>(true))
                if (f.sharedMesh != null && HasData(f.sharedMesh)) return true;
            return false;
        }

        public static void RefreshQueued() => RefreshQueued(null);

        /// <summary>Refreshes the queued models now. Returns the number of meshes built or rebuilt.</summary>
        public static int RefreshQueued(VGResult result)
        {
            var paths = s_Queue.ToList();
            s_Queue.Clear();
            result = result ?? new VGResult();
            foreach (string path in paths) RefreshModel(path, result);
            return result.built + result.rebuilt;
        }

        /// <summary>Builds the data of a flagged model, and rebuilds stale data of any model that has some.</summary>
        public static void RefreshModel(string modelPath, VGResult result)
        {
            bool flagged = VGImportFlag.IsEnabled(modelPath);
            int min = Mathf.Max(1, VGProjectSettings.instance.minTriangles);
            foreach (var mesh in MeshesOfModel(modelPath))
            {
                if (HasData(mesh)) { if (IsStale(mesh)) EnsureData(mesh, result); }
                else if (flagged && TriangleCount(mesh) >= min) EnsureData(mesh, result);
            }
        }

        // ---------------------------------------------------------------- scene conversion

        /// <summary>Every object of the scene that has a MeshFilter (inactive ones too).</summary>
        public static IEnumerable<MeshFilter> Filters(Scene scene)
        {
            foreach (var root in scene.GetRootGameObjects())
                foreach (var f in root.GetComponentsInChildren<MeshFilter>(true)) yield return f;
        }

        public static IEnumerable<VirtualGeometryRenderer> Renderers(Scene scene)
        {
            foreach (var root in scene.GetRootGameObjects())
                foreach (var r in root.GetComponentsInChildren<VirtualGeometryRenderer>(true)) yield return r;
        }

        /// <summary>True when the renderer draws data generated by the automatic setup.</summary>
        public static bool IsGenerated(VirtualGeometryRenderer r)
        {
            if (r.mesh == null) return false;
            string p = AssetDatabase.GetAssetPath(r.mesh);
            return !string.IsNullOrEmpty(p) && p.StartsWith(VGProjectSettings.DataFolder + "/", StringComparison.Ordinal);
        }

        /// <summary>
        /// Converts one scene as a sequence of small steps (one mesh build per step) so a window can show progress and cancel.
        /// Everything done to scene objects is one Undo step.
        /// </summary>
        public static IEnumerator ConvertScene(Scene scene, VGResult result, Func<bool> cancelled = null)
        {
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Use Virtual Geometry");
            var wanted = new List<(MeshFilter filter, VGMeshAsset data)>();
            var byMesh = new Dictionary<Mesh, VGMeshAsset>();
            var filters = Filters(scene).ToList();
            for (int i = 0; i < filters.Count; i++)
            {
                var f = filters[i];
                var why = Check(f);
                if (why != VGSkip.None) { if (why != VGSkip.NoMesh) result.Skip(why); continue; }
                if (!byMesh.TryGetValue(f.sharedMesh, out var data))
                {
                    yield return new VGStep((float)i / filters.Count, f.sharedMesh.name);
                    data = EnsureData(f.sharedMesh, result);
                    byMesh[f.sharedMesh] = data;
                    if (cancelled != null && cancelled()) { result.cancelled = true; break; }
                }
                if (data == null) result.Skip(VGSkip.BuildFailed);
                else wanted.Add((f, data));
            }
            foreach (var (filter, data) in wanted) Apply(filter, data, result);
            if (wanted.Count > 0 && scene.IsValid()) EditorSceneManager.MarkSceneDirty(scene);
            Undo.CollapseUndoOperations(group);
        }

        static void Apply(MeshFilter filter, VGMeshAsset data, VGResult result)
        {
            var go = filter.gameObject;
            var mr = go.GetComponent<MeshRenderer>();
            var r = go.GetComponent<VirtualGeometryRenderer>();
            bool added = r == null;
            if (!added && r.mesh != null && !IsGenerated(r)) return; // set up by hand: leave it alone
            if (added) r = Undo.AddComponent<VirtualGeometryRenderer>(go);
            else if (r.mesh == data && r.fallbackRenderer == mr) return;
            else Undo.RecordObject(r, "Update Virtual Geometry Renderer");
            r.mesh = data;
            r.fallbackRenderer = mr;
            if (added) CopyMaterial(r, mr.sharedMaterial);
            PrefabUtility.RecordPrefabInstancePropertyModifications(r);
            EditorUtility.SetDirty(r);
            if (added) result.added++; else result.updated++;
        }

        static void CopyMaterial(VirtualGeometryRenderer r, Material m)
        {
            if (m == null) return;
            if (m.HasProperty("_BaseColor")) r.baseColor = m.GetColor("_BaseColor");
            else if (m.HasProperty("_Color")) r.baseColor = m.GetColor("_Color");
            if (m.HasProperty("_Metallic")) r.metallic = m.GetFloat("_Metallic");
            if (m.HasProperty("_Smoothness")) r.smoothness = m.GetFloat("_Smoothness");
            if (m.HasProperty("_Cull")) r.twoSided = m.GetFloat("_Cull") < 0.5f;
            if (m.HasProperty("_BaseMap")) { var st = m.GetTextureScale("_BaseMap"); var of = m.GetTextureOffset("_BaseMap"); r.tilingOffset = new Vector4(st.x, st.y, of.x, of.y); }
        }

        /// <summary>Rebuilds stale data used by renderers of a scene. Returns how many meshes were rebuilt.</summary>
        public static int RebuildStale(Scene scene)
        {
            var result = new VGResult();
            var done = new HashSet<Mesh>();
            foreach (var r in Renderers(scene))
            {
                var source = r.mesh != null ? r.mesh.sourceMesh : null;
                if (source == null || !done.Add(source) || !IsStale(source)) continue;
                EnsureData(source, result);
            }
            return result.rebuilt;
        }

        /// <summary>Meshes of the scene whose generated data is older than the mesh.</summary>
        public static int CountStale(Scene scene)
        {
            var seen = new HashSet<Mesh>();
            foreach (var r in Renderers(scene))
            {
                var source = r.mesh != null ? r.mesh.sourceMesh : null;
                if (source != null && IsProjectAsset(source) && IsGenerated(r) && IsStale(source)) seen.Add(source);
            }
            return seen.Count;
        }

        // ---------------------------------------------------------------- removal

        /// <summary>Removes the renderers the automatic setup added (those drawing generated data) and shows the ordinary meshes again.</summary>
        public static int RemoveFromScene(Scene scene)
        {
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Remove Virtual Geometry");
            int n = 0;
            foreach (var r in Renderers(scene).Where(IsGenerated).ToList())
            {
                if (r.fallbackRenderer != null && !r.fallbackRenderer.enabled)
                {
                    Undo.RecordObject(r.fallbackRenderer, "Remove Virtual Geometry");
                    r.fallbackRenderer.enabled = true;
                }
                Undo.DestroyObjectImmediate(r);
                n++;
            }
            if (n > 0 && scene.IsValid()) EditorSceneManager.MarkSceneDirty(scene);
            Undo.CollapseUndoOperations(group);
            return n;
        }

        /// <summary>Clears the import flag of every model and deletes the generated data files. Scenes must have been cleaned first.</summary>
        public static int RemoveProjectData()
        {
            foreach (string guid in AssetDatabase.FindAssets("t:Model"))
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                if (VGImportFlag.IsEnabled(path)) VGImportFlag.SetAndReimport(path, false);
            }
            int n = 0;
            string folder = VGProjectSettings.DataFolder;
            if (!AssetDatabase.IsValidFolder(folder)) return 0;
            foreach (string guid in AssetDatabase.FindAssets("t:VGMeshAsset", new[] { folder }))
                if (AssetDatabase.DeleteAsset(AssetDatabase.GUIDToAssetPath(guid))) n++;
            return n;
        }

        // ---------------------------------------------------------------- project scope

        public static List<string> ProjectScenes() =>
            AssetDatabase.FindAssets("t:Scene", new[] { "Assets" }).Select(AssetDatabase.GUIDToAssetPath).ToList();

        /// <summary>Converts or cleans each scene of the project (open ones stay open). Scene files are saved.</summary>
        public static IEnumerator ForEachProjectScene(bool convert, VGResult result, Func<bool> cancelled = null)
        {
            var scenePaths = ProjectScenes();
            for (int i = 0; i < scenePaths.Count; i++)
            {
                if (cancelled != null && cancelled()) { result.cancelled = true; yield break; }
                string path = scenePaths[i];
                var scene = SceneManager.GetSceneByPath(path);
                bool wasOpen = scene.IsValid() && scene.isLoaded;
                if (!wasOpen) scene = EditorSceneManager.OpenScene(path, OpenSceneMode.Additive);
                try
                {
                    yield return new VGStep((float)i / scenePaths.Count, path);
                    int before = result.added + result.updated + result.removed;
                    if (convert)
                    {
                        var steps = ConvertScene(scene, result, cancelled);
                        while (steps.MoveNext())
                        {
                            var inner = (VGStep)steps.Current;
                            yield return new VGStep((i + inner.fraction) / scenePaths.Count, path + ": " + inner.text);
                        }
                    }
                    else result.removed += RemoveFromScene(scene);
                    result.scenes++;
                    if (result.added + result.updated + result.removed != before) EditorSceneManager.SaveScene(scene);
                }
                finally
                {
                    if (!wasOpen) EditorSceneManager.CloseScene(scene, true);
                }
            }
        }
    }
}
