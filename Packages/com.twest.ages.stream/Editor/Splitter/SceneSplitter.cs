// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Cuts a scene into a persistent scene, one additive scene per cell and a cooked
    /// StreamingLayout (DESIGN §10.3). The source scene is never changed. Running it
    /// again on the same input changes no file.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class SceneSplitter
    {
        // Opening a scene in Single mode unloads assets that only locals refer to. The
        // unload pass does see statics, so what a split still needs is held here.
        static readonly List<Object> s_Held = new List<Object>();

        const int Version = 1;

        /// <summary>
        /// Runs collection, scan and generation only: writes no files. result.layout is
        /// a temporary, uncooked layout for the cell view.
        /// </summary>
        public static SplitResult Preview(SceneAsset source, StreamingSettings settings, SplitOptions options = null)
        {
            var o = options ?? new SplitOptions();
            var result = new SplitResult();
            var steps = Run(source, settings, o, result, previewOnly: true);
            try { while (steps.MoveNext()) { } }
            finally { (steps as IDisposable)?.Dispose(); }
            return result;
        }

        public static SplitResult Split(SceneAsset source, StreamingSettings settings, SplitOptions options = null)
        {
            var result = new SplitResult();
            var steps = Run(source, settings, options ?? new SplitOptions(), result);
            try { while (steps.MoveNext()) { } }
            finally { (steps as IDisposable)?.Dispose(); }
            return result;
        }

        /// <summary>
        /// The split as steps, so a window can show progress and cancel (dispose the
        /// enumerator). Errors end it with result.success = false.
        /// </summary>
        internal static IEnumerator<SplitProgress> Run(SceneAsset source, StreamingSettings settings,
                                                        SplitOptions options, SplitResult result, bool previewOnly = false)
        {
            var clock = Stopwatch.StartNew();
            if (!Check(source, settings, result)) yield break;
            string sourcePath = AssetDatabase.GetAssetPath(source);
            string name = Path.GetFileNameWithoutExtension(sourcePath);
            string outRoot = (string.IsNullOrEmpty(options.outputFolder) ? settings.outputFolder : options.outputFolder).TrimEnd('/');
            CellSceneWriter.EnsureFolder(outRoot);
            string work = $"{outRoot}/__work_{name}.unity";
            string persistent = $"{outRoot}/{name}_Streaming.unity";
            string layoutPath = $"{outRoot}/{name}_Layout.asset";
            string manifestPath = $"{outRoot}/{name}_split.json";
            var backend = options.backend ?? new NativeSplitBackend();
            var manifest = SplitManifest.Load(manifestPath);
            var setup = EditorSceneManager.GetSceneManagerSetup();

            AssetDatabase.DeleteAsset(work);
            if (!AssetDatabase.CopyAsset(sourcePath, work))
            {
                Fail(result, $"Could not copy {sourcePath} to {work}.", source);
                yield break;
            }
            try
            {
                yield return new SplitProgress(0.02f, "Opening a copy of the scene");
                s_Held.Add(source);
                s_Held.Add(settings);
                var scene = EditorSceneManager.OpenScene(work, OpenSceneMode.Single);

                yield return new SplitProgress(0.05f, "Collecting objects");
                var units = ObjectCollector.Collect(scene, result.issues);
                result.units = units.Count;

                yield return new SplitProgress(0.15f, "Scanning references");
                var refs = ReferenceScanner.Scan(units, result.issues);
                result.references = refs.Count;

                yield return new SplitProgress(0.3f, "Generating cells");
                var layers = CollectLayers(units, result.issues);
                var input = BuildInput(settings, options, units, refs, layers, out var layerDescs, result.issues);
                if (result.issues.Any(i => i.Severity == AgesSeverity.Error)) yield break;
                StreamGenerateOutput output;
                try { output = backend.Generate(input); }
                catch (Exception e)
                {
                    Fail(result, $"Generation failed: {e.Message}", settings);
                    yield break;
                }
                result.clusters = output.clusterCount;
                foreach (string w in output.warnings) result.issues.Add(AgesIssue.Warning(w, settings));

                // Always-loaded cells without layers are the persistent scene, not cells.
                var holdsProxies = new HashSet<uint>(output.proxies.Select(p => p.proxy_cell));
                var remap = new int[output.cells.Length];
                var kept = new List<int>();
                for (int i = 0; i < output.cells.Length; i++)
                {
                    var c = output.cells[i];
                    bool stays = (c.flags & AgesStreamH.AGES_STREAM_CELL_ALWAYS_LOADED) != 0 && c.layer_count == 0
                                 && !holdsProxies.Contains((uint)i);
                    remap[i] = stays ? -1 : kept.Count;
                    if (!stays) kept.Add(i);
                }
                var members = kept.Select(_ => new List<Unit>()).ToArray();
                for (int i = 0; i < units.Count; i++)
                {
                    uint cell = output.objectCells[i];
                    if (remap[cell] >= 0) members[remap[cell]].Add(units[i]);
                    else result.persistentUnits++;
                    if (!units[i].alwaysLoaded) result.spatialUnits++;
                }

                result.cells = kept.Count;
                result.largestObjects = members.Length > 0 ? members.Max(m => m.Count) : 0;
                result.largestVertices = members.Length > 0 ? members.Max(m => m.Sum(u => u.vertices)) : 0;
                if (members.Length > 0)
                    result.largestCellPaths.AddRange(members.OrderByDescending(m => m.Count).First().Select(u => u.path));
                var unitCells = new List<SplitManifest.UnitCell>(units.Count);
                for (int i = 0; i < units.Count; i++)
                {
                    int cell = remap[output.objectCells[i]];
                    unitCells.Add(new SplitManifest.UnitCell { path = units[i].path, cell = cell < 0 ? "" : output.cells[output.objectCells[i]].key.ToString("x16") });
                }
                if (previewOnly)
                {
                    result.layout = PreviewLayout(settings, layers, output, kept);
                    result.success = true;
                    yield break;
                }

                var cells = new AgesStreamCellDesc[kept.Count];
                var entries = new List<CellEntry>(kept.Count);
                var written = new HashSet<string>(StringComparer.Ordinal);
                for (int i = 0; i < kept.Count; i++)
                {
                    var c = output.cells[kept[i]];
                    c.payload = (ulong)i;
                    cells[i] = c;
                    string grid = CellSceneWriter.SafeName(settings.grids[(int)c.grid].name);
                    string path = $"{outRoot}/Cells/{grid}/{c.key:x16}.unity";
                    if (!written.Add(path)) { Fail(result, $"Two cells share the key {c.key:x16}.", settings); yield break; }

                    var entry = Entry(c, output.layerIndices);
                    entry.scenePath = path;
                    entry.address = $"{name}/{grid}/{c.key:x16}";
                    entries.Add(entry);

                    var content = Fnv64.New();
                    content.Add(Version);
                    content.Add(c.key);
                    foreach (var u in members[i]) content.Add(u.signature);
                    if (manifest.Unchanged(path, content.value))
                    {
                        foreach (var u in members[i]) Object.DestroyImmediate(u.go);
                        result.scenesUnchanged++;
                    }
                    else
                    {
                        MarkUnits(members[i]);
                        CellSceneWriter.Write(path, members[i]);
                        manifest.Written(path, content.value);
                        result.scenesWritten++;
                    }
                    int count = members[i].Count;
                    long vertices = members[i].Sum(u => u.vertices);
                    if (count > options.maxObjectsPerCell || vertices > options.maxVerticesPerCell)
                        result.issues.Add(AgesIssue.Warning(
                            $"Cell {c.key:x16} ({grid}) holds {count} objects and {vertices} vertices: activating it may cause a frame spike.", settings));
                    if ((i & 15) == 0)
                        yield return new SplitProgress(0.35f + 0.5f * i / Math.Max(1, kept.Count), $"Writing cells {i}/{kept.Count}");
                }

                // Cells that no longer exist.
                if (AssetDatabase.IsValidFolder($"{outRoot}/Cells"))
                    foreach (string guid in AssetDatabase.FindAssets("t:Scene", new[] { $"{outRoot}/Cells" }))
                    {
                        string p = AssetDatabase.GUIDToAssetPath(guid);
                        if (written.Contains(p)) continue;
                        AssetDatabase.DeleteAsset(p);
                        manifest.Remove(p);
                        result.scenesDeleted++;
                    }

                yield return new SplitProgress(0.87f, "Cooking the layout");
                var proxies = new List<AgesStreamProxyDesc>();
                foreach (var p in output.proxies)
                {
                    int pc = remap[p.proxy_cell], sc = remap[p.source_cell];
                    if (pc < 0 || sc < 0) continue;
                    var d = p;
                    d.proxy_cell = (uint)pc;
                    d.source_cell = (uint)sc;
                    d.payload = (ulong)proxies.Count;
                    proxies.Add(d);
                }
                result.proxies = proxies.Count;
                foreach (var e in entries) e.sceneGuid = AssetDatabase.AssetPathToGUID(e.scenePath);
                byte[] blob;
                try
                {
                    blob = backend.Cook(input.grids, layerDescs, output.layerIndices, cells, proxies.ToArray(),
                                        settings.layerLogicAll ? AgesStreamH.AGES_STREAM_LAYOUT_LAYER_AND : 0);
                }
                catch (Exception e)
                {
                    Fail(result, $"Cooking the layout failed: {e.Message}", settings);
                    yield break;
                }

                var layout = WriteLayout(layoutPath, settings, layers, entries, proxies, blob);
                s_Held.Add(layout); // until the scenes are restored below
                result.layout = layout;
                result.layoutPath = layoutPath;
                result.Report = BuildReport(settings, result, entries, members);
                if (layout.splitReport != result.Report)
                {
                    layout.splitReport = result.Report;
                    EditorUtility.SetDirty(layout);
                    AssetDatabase.SaveAssetIfDirty(layout);
                }

                yield return new SplitProgress(0.93f, "Saving the persistent scene");
                var persistentContent = Fnv64.New();
                persistentContent.Add(Version);
                persistentContent.Add(Fnv64.OfFile(sourcePath));
                persistentContent.Add(AssetDatabase.AssetPathToGUID(layoutPath));
                if (!manifest.Unchanged(persistent, persistentContent.value))
                {
                    AttachWorld(scene, layout);
                    if (!EditorSceneManager.SaveScene(scene, persistent)) throw new SplitException($"could not save {persistent}");
                    manifest.Written(persistent, persistentContent.value);
                    result.scenesWritten++;
                }
                else result.scenesUnchanged++;
                result.persistentScenePath = persistent;
                manifest.settings = AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(settings));
                manifest.source = AssetDatabase.AssetPathToGUID(sourcePath);
                manifest.sourceHash = Fnv64.OfFile(sourcePath).ToString("x16");
                manifest.units = unitCells;
                manifest.Save(manifestPath);

                if (options.registerInBuildSettings) RegisterBuildScenes(persistent, entries);
#if AGES_STREAM_ADDRESSABLES
                if (settings.loaderMode == CellLoaderMode.Addressables) AddressableCells.Register(entries);
#else
                if (settings.loaderMode == CellLoaderMode.Addressables)
                    result.issues.Add(AgesIssue.Warning("Addressables mode is set but com.unity.addressables is not installed.", settings));
#endif
                result.success = true;
            }
            finally
            {
                // Leave the editor as it was, also after a cancel or an exception.
                if (setup.Length > 0 && setup.All(s => !string.IsNullOrEmpty(s.path)))
                    EditorSceneManager.RestoreSceneManagerSetup(setup);
                else EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
                s_Held.Clear();
                AssetDatabase.DeleteAsset(work);
                result.seconds = clock.Elapsed.TotalSeconds;
            }
        }

        static unsafe Vector3Int Coord(AgesStreamCellDesc c) => new Vector3Int(c.coord[0], c.coord[1], c.coord[2]);

        static CellEntry Entry(AgesStreamCellDesc c, uint[] layerIndices)
        {
            var layers = new int[c.layer_count];
            for (int k = 0; k < layers.Length; k++) layers[k] = (int)layerIndices[c.layer_first + k];
            return new CellEntry
            {
                key = c.key, grid = (int)c.grid, level = c.level, coord = Coord(c),
                layers = layers, flags = c.flags, bounds = ToBounds(c.bounds),
            };
        }

        static StreamingLayout PreviewLayout(StreamingSettings settings, List<StreamLayer> layers,
                                             StreamGenerateOutput output, List<int> kept)
        {
            var layout = ScriptableObject.CreateInstance<StreamingLayout>();
            layout.name = "Preview";
            layout.hideFlags = HideFlags.DontSave;
            layout.grids = settings.grids.ToList();
            layout.layers = layers;
            layout.cells = kept.Select(i => Entry(output.cells[i], output.layerIndices)).ToList();
            return layout;
        }

        static bool Check(SceneAsset source, StreamingSettings settings, SplitResult result)
        {
            if (source == null) { Fail(result, "Pick a source scene.", null); return false; }
            if (settings == null) { Fail(result, "Pick Streaming Settings.", null); return false; }
            foreach (var i in StreamingValidation.Settings(settings))
                if (i.Severity == AgesSeverity.Error) result.issues.Add(i);
            if (result.issues.Count > 0) return false;
            for (int i = 0; i < SceneManager.sceneCount; i++)
            {
                var s = SceneManager.GetSceneAt(i);
                if (!s.isDirty) continue;
                result.issues.Add(AgesIssue.Error($"Save the open scene '{(s.name.Length > 0 ? s.name : "Untitled")}' first.")
                    .WithFix("Save open scenes", () => EditorSceneManager.SaveOpenScenes()));
                return false;
            }
            return true;
        }

        static void Fail(SplitResult result, string message, Object context)
        {
            result.issues.Add(AgesIssue.Error(message, context));
            result.success = false;
        }

        /// <summary>The layers the units use and their parents, parents first, in a stable order.</summary>
        static List<StreamLayer> CollectLayers(List<Unit> units, List<AgesIssue> issues)
        {
            var set = new HashSet<StreamLayer>();
            foreach (var u in units)
            {
                u.layers = u.go.GetComponentsInChildren<StreamLayerMember>(true)
                    .SelectMany(m => m.layers).Where(l => l != null).Distinct().ToArray();
                foreach (var l in u.layers)
                    for (var p = l; p != null && set.Add(p); p = p.parent) { }
            }
            int Depth(StreamLayer l)
            {
                int d = 0;
                var seen = new HashSet<StreamLayer>();
                for (var p = l.parent; p != null && seen.Add(p); p = p.parent) d++;
                return d;
            }
            var layers = set.OrderBy(Depth).ThenBy(l => l.layerName, StringComparer.Ordinal)
                            .ThenBy(l => AssetDatabase.GetAssetPath(l), StringComparer.Ordinal).ToList();
            foreach (var l in layers) issues.AddRange(StreamingValidation.Layer(l).Where(i => i.Severity == AgesSeverity.Error));
            foreach (var g in layers.GroupBy(l => l.layerName).Where(g => g.Count() > 1))
                issues.Add(AgesIssue.Error($"Two layers are named '{g.Key}'.", g.First()));
            return layers;
        }

        internal static AgesStreamGridDesc[] GridDescs(IReadOnlyList<GridSettings> grids) => grids.Select(g =>
        {
            uint flags = 0;
            if (g.is3D) flags |= AgesStreamH.AGES_STREAM_GRID_3D;
            if (g.blockOnSlow) flags |= AgesStreamH.AGES_STREAM_GRID_BLOCK_ON_SLOW;
            if (g.heightCulling) flags |= AgesStreamH.AGES_STREAM_GRID_Z_CULLING;
            if (g.isProxyGrid) flags |= AgesStreamH.AGES_STREAM_GRID_PROXY;
            if (g.unaligned) flags |= AgesStreamH.AGES_STREAM_GRID_UNALIGNED;
            return new AgesStreamGridDesc
            {
                name_id = AgesCore.NameId(g.name), kind = (int)g.kind, cell_size = g.cellSize,
                loading_range = g.loadingRange, origin = ToVec(g.origin), priority = g.priority, flags = flags,
                proxy_source_grid = g.isProxyGrid ? (uint)g.proxySourceGrid : AgesStreamH.AGES_STREAM_NONE,
            };
        }).ToArray();

        static StreamGenerateInput BuildInput(StreamingSettings settings, SplitOptions options, List<Unit> units,
                                              List<(int from, int to)> refs, List<StreamLayer> layers,
                                              out AgesStreamLayerDesc[] layerDescs, List<AgesIssue> issues)
        {
            layerDescs = layers.Select(l => new AgesStreamLayerDesc
            {
                name_id = l.NameId,
                parent = l.parent != null ? (uint)layers.IndexOf(l.parent) : AgesStreamH.AGES_STREAM_NONE,
                initial_state = (int)l.initialState,
                priority = l.priority,
            }).ToArray();

            int autoProxy = options.defaultProxyLayer == -2 ? (settings.proxyLayers.Count > 0 ? 0 : -1) : options.defaultProxyLayer;
            var layerIndices = new List<uint>();
            var objects = new AgesStreamGenObject[units.Count];
            for (int i = 0; i < units.Count; i++)
            {
                var u = units[i];
                var o = u.go.GetComponent<StreamGridOverride>();
                u.grid = o != null && o.grid >= 0 ? o.grid : settings.defaultGrid;
                u.proxyLayer = o != null ? o.proxyLayer : autoProxy;
                if (u.grid >= settings.grids.Count || settings.grids[u.grid].isProxyGrid)
                {
                    issues.Add(AgesIssue.Error($"'{u.label}' asks for grid {u.grid}, which is missing or a proxy grid.", settings));
                    u.grid = settings.defaultGrid;
                }
                if (u.proxyLayer >= settings.proxyLayers.Count)
                {
                    issues.Add(AgesIssue.Error($"'{u.label}' asks for proxy layer {u.proxyLayer}, which does not exist.", settings));
                    u.proxyLayer = -1;
                }
                if (u.alwaysLoaded) u.proxyLayer = -1;
                var mine = u.layers.Select(l => (uint)layers.IndexOf(l)).OrderBy(x => x).ToArray();
                var b = u.hasBounds ? u.bounds : new Bounds(u.go.transform.position, Vector3.zero);
                objects[i] = new AgesStreamGenObject
                {
                    id = (ulong)i + 1,
                    bounds = new AgesStreamAabb { min = ToVec(b.min), max = ToVec(b.max) },
                    grid = (uint)u.grid,
                    layer_first = (uint)layerIndices.Count,
                    layer_count = (uint)mine.Length,
                    proxy_layer = u.proxyLayer < 0 ? AgesStreamH.AGES_STREAM_NONE : (uint)u.proxyLayer,
                    flags = u.alwaysLoaded ? 0 : AgesStreamH.AGES_STREAM_OBJ_SPATIAL,
                };
                layerIndices.AddRange(mine);
            }

            return new StreamGenerateInput
            {
                grids = GridDescs(settings.grids),
                layers = layerDescs,
                layerIndices = layerIndices.ToArray(),
                objects = objects,
                references = refs.Select(r => new AgesStreamGenRef { from = (uint)r.from, to = (uint)r.to }).ToArray(),
                proxyLayers = settings.proxyLayers.Select(p => new AgesStreamGenProxyLayer
                {
                    name_id = AgesCore.NameId(p.name),
                    grid = (uint)p.grid,
                    parent = p.parent < 0 ? AgesStreamH.AGES_STREAM_NONE : (uint)p.parent,
                    flags = p.spatial ? AgesStreamH.AGES_STREAM_PROXY_LAYER_SPATIAL : 0,
                }).ToArray(),
                flags = settings.layerLogicAll ? AgesStreamH.AGES_STREAM_LAYOUT_LAYER_AND : 0,
                boundsMode = settings.boundsMode,
            };
        }

        /// <summary>Records each unit's grid and proxy layer on its copy, which the proxy baker reads.</summary>
        static void MarkUnits(List<Unit> units)
        {
            foreach (var u in units)
            {
                if (!u.go.TryGetComponent<StreamGridOverride>(out var o)) o = u.go.AddComponent<StreamGridOverride>();
                o.grid = u.grid;
                o.proxyLayer = u.proxyLayer;
            }
        }

        static StreamingLayout WriteLayout(string path, StreamingSettings settings, List<StreamLayer> layers,
                                           List<CellEntry> cells, List<AgesStreamProxyDesc> proxies, byte[] blob)
        {
            var next = ScriptableObject.CreateInstance<StreamingLayout>();
            next.name = Path.GetFileNameWithoutExtension(path);
            next.grids = settings.grids.Select(g => JsonUtility.FromJson<GridSettings>(JsonUtility.ToJson(g))).ToList();
            next.layers = layers;
            next.cells = cells;
            next.proxies = proxies.Select(p => new ProxyEntry
            {
                proxyCell = (int)p.proxy_cell, sourceCell = (int)p.source_cell, proxyLayer = (int)p.proxy_layer,
            }).ToList();
            next.cookedLayout = blob;
            next.layoutHash = StreamingNative.HashLayout(blob);

            var existing = AssetDatabase.LoadAssetAtPath<StreamingLayout>(path);
            if (existing == null)
            {
                AssetDatabase.CreateAsset(next, path);
                return next;
            }
            next.splitReport = existing.splitReport;
            if (EditorJsonUtility.ToJson(next) != EditorJsonUtility.ToJson(existing))
            {
                EditorUtility.CopySerialized(next, existing);
                EditorUtility.SetDirty(existing);
                AssetDatabase.SaveAssetIfDirty(existing);
            }
            Object.DestroyImmediate(next);
            return existing;
        }

        static void AttachWorld(Scene scene, StreamingLayout layout)
        {
            var world = scene.GetRootGameObjects().SelectMany(r => r.GetComponentsInChildren<StreamingWorld>(true)).FirstOrDefault();
            if (world == null)
            {
                var go = new GameObject("Streaming World");
                SceneManager.MoveGameObjectToScene(go, scene);
                world = go.AddComponent<StreamingWorld>();
            }
            using var so = new SerializedObject(world);
            so.FindProperty("layout").objectReferenceValue = layout;
            so.ApplyModifiedPropertiesWithoutUndo();
        }

        static void RegisterBuildScenes(string persistent, List<CellEntry> cells)
        {
            var list = EditorBuildSettings.scenes.ToList();
            var have = new HashSet<string>(list.Select(s => s.path));
            foreach (string p in new[] { persistent }.Concat(cells.Select(c => c.scenePath)))
                if (have.Add(p)) list.Add(new EditorBuildSettingsScene(p, true));
            EditorBuildSettings.scenes = list.ToArray();
        }

        static string BuildReport(StreamingSettings settings, SplitResult r, List<CellEntry> cells, List<Unit>[] members)
        {
            var b = new StringBuilder();
            b.AppendLine($"Objects: {r.units} ({r.spatialUnits} spatial, {r.persistentUnits} in the persistent scene)");
            b.AppendLine($"Cells: {r.cells}   Proxies: {r.proxies}   Reference clusters: {r.clusters}   References: {r.references}");
            for (int g = 0; g < settings.grids.Count; g++)
            {
                var counts = Enumerable.Range(0, cells.Count).Where(i => cells[i].grid == g).Select(i => members[i].Count).ToList();
                if (counts.Count > 0)
                    b.AppendLine($"Grid '{settings.grids[g].name}': {counts.Count} cells, objects per cell avg {counts.Average():0.0}, max {counts.Max()}");
            }
            var warnings = r.issues.Where(i => i.Severity == AgesSeverity.Warning).ToList();
            b.AppendLine($"Warnings: {warnings.Count}");
            foreach (var w in warnings.Take(40)) b.AppendLine("  " + w.Message);
            b.Append("References made at runtime (GameObject.Find, singletons) are not seen by the split.");
            return b.ToString();
        }

        internal static AgesVec3 ToVec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        internal static Vector3 ToVector(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        internal static Bounds ToBounds(AgesStreamAabb a)
        {
            var b = new Bounds();
            b.SetMinMax(ToVector(a.min), ToVector(a.max));
            return b;
        }
    }
}
