// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor
{
    [Serializable]
    public sealed class ProxyBakeOptions
    {
        /// <summary>Renderers whose largest side is below this (host units) are left out.</summary>
        public float minSize = 2f;
    }

    public sealed class ProxyBakeResult
    {
        public bool success;
        public int proxies, built, unchanged, empty, deletedMeshes;
        public long vertices;
        public double seconds;
        public readonly List<AgesIssue> issues = new List<AgesIssue>();
    }

    /// <summary>
    /// Builds the proxy meshes of a layout bottom-up: level 0 from the units of the source
    /// cell, higher levels from the proxies the source cell holds (DESIGN §9, §10.3).
    /// </summary>
    public static class ProxyBaker
    {
        public static ProxyBakeResult Build(StreamingLayout layout, StreamingSettings settings = null, ProxyBakeOptions options = null)
        {
            var result = new ProxyBakeResult();
            var steps = Run(layout, settings, options ?? new ProxyBakeOptions(), result);
            try { while (steps.MoveNext()) { } }
            finally { (steps as IDisposable)?.Dispose(); }
            return result;
        }

        /// <summary>The settings that produced a layout, from the split manifest beside it.</summary>
        public static StreamingSettings FindSettings(StreamingLayout layout)
        {
            var manifest = SplitManifest.Load(SplitManifest.PathFor(layout));
            return string.IsNullOrEmpty(manifest.settings)
                ? null
                : AssetDatabase.LoadAssetAtPath<StreamingSettings>(AssetDatabase.GUIDToAssetPath(manifest.settings));
        }

        internal static IEnumerator<SplitProgress> Run(StreamingLayout layout, StreamingSettings settings,
                                                        ProxyBakeOptions options, ProxyBakeResult result)
        {
            var clock = Stopwatch.StartNew();
            if (layout == null) { result.issues.Add(AgesIssue.Error("Pick a Streaming Layout.")); yield break; }
            if (settings == null) settings = FindSettings(layout);
            if (settings == null)
            {
                result.issues.Add(AgesIssue.Error("The settings of this layout were not found: split the scene again.", layout));
                yield break;
            }
            result.proxies = layout.proxies.Count;
            string manifestPath = SplitManifest.PathFor(layout);
            var manifest = SplitManifest.Load(manifestPath);
            string folder = Path.GetDirectoryName(AssetDatabase.GetAssetPath(layout)).Replace('\\', '/') + "/Proxies";
            var meshPaths = new HashSet<string>(StringComparer.Ordinal);

            // Depth of a proxy: 0 over a normal cell, else one more than the deepest proxy of its source cell.
            var inCell = layout.proxies.Select((p, i) => (p, i)).ToLookup(x => x.p.proxyCell, x => x.i);
            var depth = new int[layout.proxies.Count];
            int Depth(int i, int guard)
            {
                if (depth[i] > 0) return depth[i] - 1;
                int d = 0;
                if (guard < 64)
                    foreach (int j in inCell[layout.proxies[i].sourceCell]) d = Math.Max(d, Depth(j, guard + 1) + 1);
                depth[i] = d + 1;
                return d;
            }

            var batches = Enumerable.Range(0, layout.proxies.Count)
                .GroupBy(i => (level: Depth(i, 0), cell: layout.proxies[i].proxyCell))
                .OrderBy(g => g.Key.level).ThenBy(g => g.Key.cell).ToList();

            int done = 0;
            foreach (var batch in batches)
            {
                yield return new SplitProgress(done++ / (float)batches.Count, $"Building proxies {done}/{batches.Count}");
                var proxyCell = layout.cells[batch.Key.cell];
                var scene = Open(proxyCell.scenePath, out bool openedProxy, result);
                if (!scene.IsValid()) yield break;
                try
                {
                    var root = Root(scene);
                    if (root == null)
                    {
                        result.issues.Add(AgesIssue.Error($"{proxyCell.scenePath} has no {CellSceneWriter.RootName}: split the scene again."));
                        yield break;
                    }

                    var baked = new List<(int proxy, Mesh mesh, Material[] materials, Vector3 pivot, bool fresh)>();
                    var signature = Fnv64.New();
                    signature.Add(options.minSize);
                    foreach (int index in batch)
                    {
                        var proxy = layout.proxies[index];
                        var source = layout.cells[proxy.sourceCell];
                        Vector3 pivot = source.bounds.size == Vector3.zero ? Vector3.zero : source.bounds.center;
                        var merger = new MeshMerger();
                        var sourceScene = Open(source.scenePath, out bool openedSource, result);
                        if (!sourceScene.IsValid()) yield break;
                        try { Gather(merger, layout, settings, proxy, source, Root(sourceScene), options, pivot); }
                        finally { if (openedSource) EditorSceneManager.CloseScene(sourceScene, true); }

                        signature.Add(index);
                        signature.Add(merger.signature.value);
                        string path = $"{folder}/{proxyCell.key:x16}_{source.key:x16}_{proxy.proxyLayer}.asset";
                        var mesh = merger.Build(out var materials);
                        if (mesh == null) result.empty++;
                        else
                        {
                            meshPaths.Add(path);
                            mesh = SaveMesh(mesh, path, out _);
                            result.vertices += mesh.vertexCount;
                        }
                        baked.Add((index, mesh, materials, pivot, true));
                    }

                    var entry = manifest.Find(proxyCell.scenePath);
                    string bake = (entry?.bake ?? "");
                    bool same = bake.Contains($"[{batch.Key.level}:{signature}]")
                                && entry.file == Fnv64.OfFile(proxyCell.scenePath).ToString("x16");
                    if (same) { result.unchanged += baked.Count; continue; }

                    var wanted = new HashSet<int>(batch);
                    foreach (var old in root.GetComponentsInChildren<StreamProxy>(true))
                        if (wanted.Contains(old.proxyIndex) || old.proxyIndex >= layout.proxies.Count
                            || layout.proxies[old.proxyIndex].proxyCell != batch.Key.cell)
                            Object.DestroyImmediate(old.gameObject);
                    foreach (var b in baked)
                    {
                        var source = layout.cells[layout.proxies[b.proxy].sourceCell];
                        var go = new GameObject($"Proxy_{source.key:x16}_{layout.proxies[b.proxy].proxyLayer}");
                        SceneManager.MoveGameObjectToScene(go, scene);
                        go.transform.SetParent(root.transform, false);
                        go.transform.position = b.pivot;
                        go.AddComponent<StreamProxy>().proxyIndex = b.proxy;
                        if (b.mesh != null)
                        {
                            go.AddComponent<MeshFilter>().sharedMesh = b.mesh;
                            go.AddComponent<MeshRenderer>().sharedMaterials = b.materials;
                        }
                        go.SetActive(false);
                        result.built++;
                    }
                    EditorSceneManager.MarkSceneDirty(scene);
                    if (!EditorSceneManager.SaveScene(scene))
                    {
                        result.issues.Add(AgesIssue.Error($"Could not save {proxyCell.scenePath}."));
                        yield break;
                    }
                    if (entry != null)
                    {
                        entry.file = Fnv64.OfFile(proxyCell.scenePath).ToString("x16");
                        // One signature per level that bakes into this scene.
                        var parts = entry.bake.Split(new[] { ']' }, StringSplitOptions.RemoveEmptyEntries)
                            .Where(s => !s.StartsWith($"[{batch.Key.level}:")).Select(s => s + "]");
                        entry.bake = string.Concat(parts) + $"[{batch.Key.level}:{signature}]";
                    }
                }
                finally { if (openedProxy) EditorSceneManager.CloseScene(scene, true); }
            }

            if (AssetDatabase.IsValidFolder(folder))
                foreach (string guid in AssetDatabase.FindAssets("t:Mesh", new[] { folder }))
                {
                    string p = AssetDatabase.GUIDToAssetPath(guid);
                    if (meshPaths.Contains(p)) continue;
                    AssetDatabase.DeleteAsset(p);
                    result.deletedMeshes++;
                }
            manifest.Save(manifestPath);
            result.seconds = clock.Elapsed.TotalSeconds;
            result.success = true;
        }

        static void Gather(MeshMerger merger, StreamingLayout layout, StreamingSettings settings, ProxyEntry proxy,
                           CellEntry source, GameObject root, ProxyBakeOptions options, Vector3 pivot)
        {
            if (root == null) return;
            bool fromProxies = (source.flags & AgesStreamH.AGES_STREAM_CELL_PROXY) != 0;
            foreach (Transform child in root.transform)
            {
                if (child.TryGetComponent<StreamProxy>(out var held))
                {
                    if (!fromProxies || held.proxyIndex >= layout.proxies.Count) continue;
                    int layer = layout.proxies[held.proxyIndex].proxyLayer;
                    if (layer >= settings.proxyLayers.Count || settings.proxyLayers[layer].parent != proxy.proxyLayer) continue;
                    // Held proxies are saved inactive; their own renderers are what we merge.
                    held.gameObject.SetActive(true);
                    merger.Add(held.gameObject, root.transform, 0, pivot);
                    held.gameObject.SetActive(false);
                }
                else if (!fromProxies && child.TryGetComponent<StreamGridOverride>(out var o) && o.proxyLayer == proxy.proxyLayer)
                    merger.Add(child.gameObject, root.transform, options.minSize, pivot);
            }
        }

        static Mesh SaveMesh(Mesh mesh, string path, out bool changed)
        {
            CellSceneWriter.EnsureFolder(Path.GetDirectoryName(path));
            mesh.name = Path.GetFileNameWithoutExtension(path);
            var existing = AssetDatabase.LoadAssetAtPath<Mesh>(path);
            changed = true;
            if (existing == null)
            {
                AssetDatabase.CreateAsset(mesh, path);
                return mesh;
            }
            if (EditorJsonUtility.ToJson(existing) == EditorJsonUtility.ToJson(mesh)) changed = false;
            else
            {
                EditorUtility.CopySerialized(mesh, existing);
                EditorUtility.SetDirty(existing);
                AssetDatabase.SaveAssetIfDirty(existing);
            }
            Object.DestroyImmediate(mesh);
            return existing;
        }

        static Scene Open(string path, out bool opened, ProxyBakeResult result)
        {
            opened = false;
            var scene = SceneManager.GetSceneByPath(path);
            if (scene.IsValid() && scene.isLoaded)
            {
                if (!scene.isDirty) return scene;
                result.issues.Add(AgesIssue.Error($"Save {path} first.").WithFix("Save open scenes", () => EditorSceneManager.SaveOpenScenes()));
                return default;
            }
            if (!File.Exists(path))
            {
                result.issues.Add(AgesIssue.Error($"{path} is missing: split the scene again."));
                return default;
            }
            opened = true;
            return EditorSceneManager.OpenScene(path, OpenSceneMode.Additive);
        }

        static GameObject Root(Scene scene) => scene.GetRootGameObjects().FirstOrDefault(g => g.name == CellSceneWriter.RootName);
    }
}
