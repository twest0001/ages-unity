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
    public enum VGSkip { None, NoMesh, NotAsset, Skinned, Tiny, NotStatic, AlphaTested, NoMaterial, BuildFailed, PrefabInstance, LowerLod }

    /// <summary>An object left alone, and why.</summary>
    public readonly struct VGSkipped
    {
        public readonly GameObject obj;
        public readonly string name;
        public readonly VGSkip why;
        public VGSkipped(GameObject obj, VGSkip why) { this.obj = obj; name = obj.name; this.why = why; }
    }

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
        /// <summary>One entry per skipped object, with the reason; the window lists them.</summary>
        public readonly List<VGSkipped> details = new List<VGSkipped>();

        public void Skip(VGSkip why, GameObject obj = null)
        {
            skipped.TryGetValue(why, out int n);
            skipped[why] = n + 1;
            if (obj != null && details.Count < 500) details.Add(new VGSkipped(obj, why));
        }

        /// <summary>A sentence for one object: why it was left as an ordinary mesh and what to do about it.</summary>
        public static string Explain(VGSkip s)
        {
            switch (s)
            {
                case VGSkip.Tiny: return "fewer triangles than the threshold (lower Minimum triangles to include it)";
                case VGSkip.NotStatic: return "not marked Static (mark it Static, or turn off Static objects only)";
                case VGSkip.Skinned: return "skinned meshes are not supported";
                case VGSkip.AlphaTested: return "a material is alpha tested; masked materials need a hand-tuned build";
                case VGSkip.NotAsset: return "its mesh is not a project asset (a procedural or built-in mesh)";
                case VGSkip.BuildFailed: return "building its data failed (see the Console)";
                case VGSkip.PrefabInstance: return "part of a prefab instance: convert the prefab asset (Use VG for prefab assets) or allow overrides";
                case VGSkip.NoMaterial: return "a material slot has no material";
                case VGSkip.LowerLod: return "a lower level of its LOD group: the virtual geometry of the first level replaces every level";
                default: return "no mesh";
            }
        }

        public static string Describe(VGSkip s)
        {
            switch (s)
            {
                case VGSkip.Tiny: return "below the triangle threshold";
                case VGSkip.NotStatic: return "not marked Static";
                case VGSkip.Skinned: return "skinned";
                case VGSkip.PrefabInstance: return "in prefab instances";
                case VGSkip.AlphaTested: return "alpha tested";
                case VGSkip.NotAsset: return "using a mesh that is not an asset";
                case VGSkip.BuildFailed: return "that failed to build";
                case VGSkip.LowerLod: return "lower LOD levels (replaced)";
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
            if (LodLevel(mr, out _) > 0) return VGSkip.LowerLod;
            if (!IsProjectAsset(mesh)) return VGSkip.NotAsset;
            var settings = VGProjectSettings.instance;
            if (settings.staticOnly && !go.isStatic) return VGSkip.NotStatic;
            if (TriangleCount(mesh) < Mathf.Max(1, settings.minTriangles)) return VGSkip.Tiny;
            var mats = mr.sharedMaterials;
            if (mats.Length == 0) return VGSkip.NoMaterial;
            foreach (var m in mats)
            {
                if (m == null) return VGSkip.NoMaterial;
                if (m.HasProperty("_AlphaClip") && m.GetFloat("_AlphaClip") > 0.5f) return VGSkip.AlphaTested;
            }
            return VGSkip.None;
        }

        /// <summary>
        /// The first LOD level of the nearest parent LOD group that lists the renderer (0 = most detailed), or -1 when no
        /// group lists it. Only level-0 renderers are converted: the cluster hierarchy is every level of detail at once.
        /// </summary>
        public static int LodLevel(Renderer renderer, out LODGroup group)
        {
            group = null;
            for (var t = renderer.transform; t != null; t = t.parent)
            {
                var g = t.GetComponent<LODGroup>();
                if (g == null) continue;
                var lods = g.GetLODs();
                for (int i = 0; i < lods.Length; i++)
                    if (lods[i].renderers != null && System.Array.IndexOf(lods[i].renderers, renderer) >= 0) { group = g; return i; }
            }
            return -1;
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

        /// <summary>
        /// Debounced, de-duplicated, time-sliced queue for the automatic rebuilds (model reimports, scene opens): nothing
        /// is built until edits stop, and each editor update builds at most a few milliseconds' worth.
        /// </summary>
        public static readonly AgesWorkQueue Queue = new AgesWorkQueue("Virtual geometry data") { BatchAssetEditing = false }; // each build re-imports its file and stamps the importer at once

        [InitializeOnLoadMethod]
        static void RegisterBuilder() => AgesBackground.RegisterBuilder("Virtual geometry data", () => RefreshQueued(null));

        /// <summary>Called after a model was imported; the data is rebuilt later, in small steps, outside the import.</summary>
        public static void QueueModel(string modelPath)
        {
            if (!VGImportFlag.IsEnabled(modelPath) && !Directory.Exists(VGProjectSettings.DataFolder)) return; // cheap: no mesh is loaded here
            s_Queue.Add(modelPath);
            Queue.Add("model:" + modelPath, () => ExpandModel(modelPath));
        }

        // One item per model finds what needs building; one item per mesh builds it.
        static void ExpandModel(string modelPath)
        {
            s_Queue.Remove(modelPath);
            bool flagged = VGImportFlag.IsEnabled(modelPath);
            if (!flagged && !AnyData(modelPath)) return;
            int min = Mathf.Max(1, VGProjectSettings.instance.minTriangles);
            foreach (var mesh in MeshesOfModel(modelPath))
            {
                var m = mesh;
                if (HasData(m)) { if (IsStale(m)) Queue.Add("mesh:" + DataPath(m), () => EnsureData(m, s_Result)); }
                else if (flagged && TriangleCount(m) >= min) Queue.Add("mesh:" + DataPath(m), () => EnsureData(m, s_Result));
            }
        }

        static readonly VGResult s_Result = new VGResult();

        static bool AnyData(string modelPath)
        {
            var root = AssetDatabase.LoadAssetAtPath<GameObject>(modelPath);
            if (root == null) return false;
            foreach (var f in root.GetComponentsInChildren<MeshFilter>(true))
                if (f.sharedMesh != null && HasData(f.sharedMesh)) return true;
            return false;
        }

        public static void RefreshQueued() => RefreshQueued(null);

        /// <summary>Refreshes everything queued now, blocking, with a progress bar. Returns the number of meshes built or rebuilt.</summary>
        public static int RefreshQueued(VGResult result)
        {
            s_Queue.Clear();
            int before = s_Result.built + s_Result.rebuilt;
            for (int guard = 0; guard < 4 && Queue.Count > 0; guard++) Queue.RunAll(); // models add mesh items while they run
            int built = s_Result.built + s_Result.rebuilt - before;
            if (result != null) { result.built += s_Result.built; result.rebuilt += s_Result.rebuilt; }
            s_Result.built = s_Result.rebuilt = 0;
            return built;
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
            var steps = ConvertFilters(Filters(scene).ToList(), result, cancelled, true);
            while (steps.MoveNext()) yield return steps.Current;
            if (scene.IsValid() && result.added + result.updated + result.removed > 0) EditorSceneManager.MarkSceneDirty(scene);
            Undo.CollapseUndoOperations(group);
        }

        /// <summary>
        /// True when the object may get its renderer here. An object that belongs to a (non-model) prefab instance is changed
        /// where the prefab is defined; changing it here makes a prefab override, which only happens when the user allows it.
        /// Models are not prefabs the project edits, so their instances count as plain objects.
        /// </summary>
        public static bool OwnedHere(GameObject go, bool allowOverrides)
        {
            if (!PrefabUtility.IsPartOfPrefabInstance(go)) return true;
            if (allowOverrides) return true;
            var outer = PrefabUtility.GetOutermostPrefabInstanceRoot(go);
            return outer == null || PrefabUtility.GetPrefabAssetType(outer) == PrefabAssetType.Model;
        }

        static IEnumerator ConvertFilters(List<MeshFilter> filters, VGResult result, Func<bool> cancelled, bool undo)
        {
            var wanted = new List<(MeshFilter filter, VGMeshAsset data)>();
            var byMesh = new Dictionary<Mesh, VGMeshAsset>();
            bool overrides = VGProjectSettings.instance.overridePrefabInstances;
            for (int i = 0; i < filters.Count; i++)
            {
                var f = filters[i];
                var why = Check(f);
                if (why == VGSkip.NoMesh) continue;
                // The size and static settings decide what gets converted; an object that already has generated data keeps
                // following its materials when the settings change afterwards.
                if ((why == VGSkip.Tiny || why == VGSkip.NotStatic) && f.TryGetComponent<VirtualGeometryRenderer>(out var existing) && IsGenerated(existing))
                    why = VGSkip.None;
                if (why == VGSkip.None && f.GetComponent<VirtualGeometryRenderer>() == null && !OwnedHere(f.gameObject, overrides))
                    why = VGSkip.PrefabInstance;
                if (why == VGSkip.LowerLod && f.TryGetComponent<VirtualGeometryRenderer>(out var lower) && IsGenerated(lower))
                {
                    // Converted by a version that did not know LOD groups: it drew this level on top of the first one.
                    if (lower.fallbackRenderer != null) { if (undo) Undo.RecordObject(lower.fallbackRenderer, "Use Virtual Geometry"); lower.fallbackRenderer.enabled = true; }
                    if (undo) Undo.DestroyObjectImmediate(lower); else Object.DestroyImmediate(lower, true);
                    result.removed++;
                }
                if (why != VGSkip.None) { result.Skip(why, f.gameObject); continue; }
                if (!byMesh.TryGetValue(f.sharedMesh, out var data))
                {
                    yield return new VGStep((float)i / filters.Count, f.sharedMesh.name);
                    data = EnsureData(f.sharedMesh, result);
                    byMesh[f.sharedMesh] = data;
                    if (cancelled != null && cancelled()) { result.cancelled = true; break; }
                }
                if (data == null) result.Skip(VGSkip.BuildFailed, f.gameObject);
                else wanted.Add((f, data));
            }
            foreach (var (filter, data) in wanted) Apply(filter, data, result, undo);
            if (wanted.Count > 0)
            {
                VGTextureBaker.Flush();
                var set = VGTextureBaker.GetOrCreateSet();
                var feature = VGFeatureSetup.FeatureOf(VGFeatureSetup.ActiveRenderer());
                if (feature != null && feature.textureSet != set)
                {
                    feature.textureSet = set;
                    EditorUtility.SetDirty(feature);
                    AssetDatabase.SaveAssets();
                }
            }
        }

        static void Apply(MeshFilter filter, VGMeshAsset data, VGResult result, bool undo)
        {
            var go = filter.gameObject;
            var mr = go.GetComponent<MeshRenderer>();
            var mats = mr.sharedMaterials;
            var r = go.GetComponent<VirtualGeometryRenderer>();
            bool added = r == null;
            if (!added && r.mesh != null && !IsGenerated(r)) return; // set up by hand: leave it alone
            string before = added ? null : EditorJsonUtility.ToJson(r);
            if (added) r = undo ? Undo.AddComponent<VirtualGeometryRenderer>(go) : go.AddComponent<VirtualGeometryRenderer>();
            else if (undo) Undo.RecordObject(r, "Update Virtual Geometry Renderer");
            r.mesh = data;
            r.fallbackRenderer = mr;
            r.fallbackLodGroup = LodLevel(mr, out var group) == 0 ? group : null;
            CopyMaterials(r, mats); // generated renderers follow their materials, textures included
            if (!added && EditorJsonUtility.ToJson(r) == before) return;
            PrefabUtility.RecordPrefabInstancePropertyModifications(r);
            EditorUtility.SetDirty(r);
            r.Refresh();
            if (added) result.added++; else result.updated++;
        }

        // Slot 0 goes into the renderer's own fields, the other slots into slotMaterials.
        static void CopyMaterials(VirtualGeometryRenderer r, Material[] mats)
        {
            var m = mats[0];
            var sl = VGTextureBaker.Resolve(m);
            r.baseMapSlice = sl.baseMap; r.normalMapSlice = sl.normalMap; r.maskMapSlice = sl.maskMap;
            if (m.HasProperty("_BumpScale")) r.normalScale = m.GetFloat("_BumpScale");
            if (m.HasProperty("_OcclusionStrength")) r.occlusionStrength = m.GetFloat("_OcclusionStrength");
            if (m.HasProperty("_BaseColor")) r.baseColor = m.GetColor("_BaseColor");
            else if (m.HasProperty("_Color")) r.baseColor = m.GetColor("_Color");
            if (m.HasProperty("_Metallic")) r.metallic = m.GetFloat("_Metallic");
            if (m.HasProperty("_Smoothness")) r.smoothness = m.GetFloat("_Smoothness");
            if (m.HasProperty("_Cull")) r.twoSided = m.GetFloat("_Cull") < 0.5f;
            if (m.HasProperty("_BaseMap")) { var st = m.GetTextureScale("_BaseMap"); var of = m.GetTextureOffset("_BaseMap"); r.tilingOffset = new Vector4(st.x, st.y, of.x, of.y); }
            r.slotMaterials = new VGSlotMaterial[mats.Length - 1];
            for (int i = 1; i < mats.Length; i++)
            {
                var slot = new VGSlotMaterial();
                m = mats[i];
                sl = VGTextureBaker.Resolve(m);
                slot.baseMapSlice = sl.baseMap; slot.normalMapSlice = sl.normalMap; slot.maskMapSlice = sl.maskMap;
                if (m.HasProperty("_BumpScale")) slot.normalScale = m.GetFloat("_BumpScale");
                if (m.HasProperty("_OcclusionStrength")) slot.occlusionStrength = m.GetFloat("_OcclusionStrength");
                if (m.HasProperty("_BaseColor")) slot.baseColor = m.GetColor("_BaseColor");
                else if (m.HasProperty("_Color")) slot.baseColor = m.GetColor("_Color");
                if (m.HasProperty("_Metallic")) slot.metallic = m.GetFloat("_Metallic");
                if (m.HasProperty("_Smoothness")) slot.smoothness = m.GetFloat("_Smoothness");
                if (m.HasProperty("_Cull")) slot.twoSided = m.GetFloat("_Cull") < 0.5f;
                if (m.HasProperty("_BaseMap")) { var st = m.GetTextureScale("_BaseMap"); var of = m.GetTextureOffset("_BaseMap"); slot.tilingOffset = new Vector4(st.x, st.y, of.x, of.y); }
                r.slotMaterials[i - 1] = slot;
            }
        }

        // ---------------------------------------------------------------- prefab assets

        /// <summary>Prefab assets under Assets that the project edits (not model files).</summary>
        public static List<string> ProjectPrefabs() =>
            AssetDatabase.FindAssets("t:Prefab", new[] { "Assets" }).Select(AssetDatabase.GUIDToAssetPath)
                .Where(p => p.EndsWith(".prefab", StringComparison.OrdinalIgnoreCase)).ToList();

        /// <summary>
        /// Edits a prefab asset: its own objects get renderers. Objects that come from a nested prefab or a base prefab are
        /// changed in that prefab, which is converted on its own, so nested prefabs and variants pick the renderers up.
        /// Returns true when the asset changed. Prefab assets have no Undo; Remove undoes this.
        /// </summary>
        public static IEnumerator ConvertPrefab(string path, VGResult result, Func<bool> cancelled = null)
        {
            var root = PrefabUtility.LoadPrefabContents(path);
            int before = result.added + result.updated + result.removed;
            try
            {
                var filters = root.GetComponentsInChildren<MeshFilter>(true).ToList();
                var steps = ConvertFilters(filters, result, cancelled, false);
                while (steps.MoveNext()) yield return steps.Current;
                if (result.added + result.updated + result.removed != before) PrefabUtility.SaveAsPrefabAsset(root, path);
            }
            finally { PrefabUtility.UnloadPrefabContents(root); }
        }

        /// <summary>Converts (or, with convert false, cleans) every prefab asset of the project.</summary>
        public static IEnumerator ForEachProjectPrefab(bool convert, VGResult result, Func<bool> cancelled = null, IList<string> only = null)
        {
            var paths = only ?? ProjectPrefabs();
            for (int i = 0; i < paths.Count; i++)
            {
                if (cancelled != null && cancelled()) { result.cancelled = true; yield break; }
                yield return new VGStep((float)i / paths.Count, paths[i]);
                if (convert)
                {
                    var steps = ConvertPrefab(paths[i], result, cancelled);
                    while (steps.MoveNext()) { }
                }
                else RemoveFromPrefab(paths[i], result);
            }
        }

        static void RemoveFromPrefab(string path, VGResult result)
        {
            var root = PrefabUtility.LoadPrefabContents(path);
            try
            {
                var generated = root.GetComponentsInChildren<VirtualGeometryRenderer>(true).Where(IsGenerated).ToList();
                if (generated.Count == 0) return;
                foreach (var r in generated)
                {
                    if (r.fallbackRenderer != null) r.fallbackRenderer.enabled = true;
                    UnityEngine.Object.DestroyImmediate(r, true);
                }
                result.removed += generated.Count;
                PrefabUtility.SaveAsPrefabAsset(root, path);
            }
            finally { PrefabUtility.UnloadPrefabContents(root); }
        }

        /// <summary>Queues the rebuild of stale data used by renderers of a scene (debounced, in small steps). Used when a scene opens.</summary>
        public static void QueueStale(Scene scene)
        {
            Queue.Add("scene:" + scene.path + "#" + scene.handle, () =>
            {
                if (!scene.IsValid() || !scene.isLoaded) return;
                var done = new HashSet<Mesh>();
                foreach (var r in Renderers(scene))
                {
                    var source = r.mesh != null ? r.mesh.sourceMesh : null;
                    if (source == null || !done.Add(source)) continue;
                    var m = source;
                    Queue.Add("mesh:" + DataPath(m), () => { if (IsStale(m)) EnsureData(m, s_Result); });
                }
                // Converted by an older version (no textures), or the texture set was deleted: bring the materials up to date.
                Queue.Add("textures:" + scene.path + "#" + scene.handle, () =>
                {
                    if (scene.IsValid() && scene.isLoaded && (CountMissingTextures(scene) > 0 || TextureSetMissing(scene))) RefreshMaterials(scene);
                });
            });
        }

        /// <summary>True when renderers point into the texture set but the active feature has none (it was deleted or never assigned).</summary>
        public static bool TextureSetMissing(Scene scene)
        {
            bool any = false;
            foreach (var r in Renderers(scene))
                if (IsGenerated(r) && (r.baseMapSlice >= 0 || r.normalMapSlice >= 0 || r.maskMapSlice >= 0)) { any = true; break; }
            if (!any) return false;
            var set = VGFeatureSetup.FeatureOf(VGFeatureSetup.ActiveRenderer())?.textureSet;
            return set == null || set.baseMaps == null;
        }

        /// <summary>Rebuilds stale data used by renderers of a scene now, with a progress bar. Returns how many meshes were rebuilt.</summary>
        public static int RebuildStale(Scene scene)
        {
            s_Queue.Clear();
            int before = s_Result.rebuilt;
            QueueStale(scene);
            for (int guard = 0; guard < 4 && Queue.Count > 0; guard++) Queue.RunAll();
            int n = s_Result.rebuilt - before;
            s_Result.built = s_Result.rebuilt = 0;
            return n;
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

        /// <summary>Generated renderers whose materials have textures that the renderer does not carry (converted before textures were supported).</summary>
        public static int CountMissingTextures(Scene scene)
        {
            int n = 0;
            foreach (var r in Renderers(scene))
            {
                if (!IsGenerated(r) || r.fallbackRenderer == null) continue;
                var mats = r.fallbackRenderer.sharedMaterials;
                for (int i = 0; i < mats.Length; i++)
                {
                    var m = mats[i];
                    if (m == null) continue;
                    var tex = m.HasProperty("_BaseMap") ? m.GetTexture("_BaseMap") : null;
                    bool has = i == 0 ? r.baseMapSlice >= 0 : (i - 1 < r.slotMaterials.Length && r.slotMaterials[i - 1].baseMapSlice >= 0);
                    if (tex != null && !has) { n++; break; }
                }
            }
            return n;
        }

        /// <summary>Re-applies materials (textures included) to the generated renderers of a scene.</summary>
        public static void RefreshMaterials(Scene scene)
        {
            var result = new VGResult();
            var steps = ConvertScene(scene, result);
            while (steps.MoveNext()) { }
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
                // A renderer that comes from a prefab asset is removed in the prefab (Remove from the whole project).
                if (PrefabUtility.IsPartOfPrefabInstance(r) && !PrefabUtility.IsAddedComponentOverride(r)) continue;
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
