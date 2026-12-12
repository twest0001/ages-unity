// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Scripting.LifecycleManagement;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    /// <summary>The element a tool window has selected, outlined in the Scene view.</summary>
    [NoAutoStaticsCleanup]
    internal static class SceneHighlight
    {
        public static Bounds? Box;
    }

    internal enum PointColor { Density, Seed, Own }

    /// <summary>Wire boxes collected into one line mesh, drawn with a single call.</summary>
    internal sealed class BoxMesh : IDisposable
    {
        readonly List<Vector3> _vertices = new List<Vector3>();
        readonly List<Color> _colors = new List<Color>();
        Mesh _mesh;
        bool _dirty;

        static readonly int[] s_Edges = { 0, 1, 1, 3, 3, 2, 2, 0, 4, 5, 5, 7, 7, 6, 6, 4, 0, 4, 1, 5, 2, 6, 3, 7 };
        static readonly Vector3[] s_Corners = new Vector3[8];

        public int Boxes => _vertices.Count / 24;

        public void Clear()
        {
            _vertices.Clear();
            _colors.Clear();
            _dirty = true;
        }

        /// <summary>A box of full size <paramref name="size"/> at a point's transform.</summary>
        public void Add(Vector3 center, Quaternion rotation, Vector3 size, Color color)
        {
            for (int i = 0; i < 8; i++)
                s_Corners[i] = center + rotation * Vector3.Scale(size,
                    new Vector3((i & 1) - 0.5f, ((i >> 1) & 1) - 0.5f, ((i >> 2) & 1) - 0.5f));
            foreach (int corner in s_Edges)
            {
                _vertices.Add(s_Corners[corner]);
                _colors.Add(color);
            }
            _dirty = true;
        }

        public void Draw(Material material)
        {
            if (_vertices.Count == 0) return;
            if (_mesh == null)
            {
                _mesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
                _dirty = true;
            }
            if (_dirty)
            {
                _mesh.Clear();
                _mesh.SetVertices(_vertices);
                _mesh.SetColors(_colors);
                _mesh.SetIndices(Enumerable.Range(0, _vertices.Count).ToArray(), MeshTopology.Lines, 0);
                _dirty = false;
            }
            material.SetPass(0);
            Graphics.DrawMeshNow(_mesh, Matrix4x4.identity);
        }

        public void Dispose()
        {
            if (_mesh != null) Object.DestroyImmediate(_mesh);
            _mesh = null;
        }
    }

    /// <summary>
    /// Draws what the library produced into the Scene view: debug boxes of nodes with
    /// debug draw on, the points of one chosen node, generated cells and the selection.
    /// Settings live in EditorPrefs; the overlay edits them.
    /// </summary>
    [NoAutoStaticsCleanup]
    internal static unsafe class SceneDrawing
    {
        public const int MaxPoints = 20000;
        const string Prefix = "Ages.Pcg.Scene.";

        public static bool DebugBoxes { get => Get("Boxes", true); set => Set("Boxes", value); }
        public static bool Cells { get => Get("Cells", false); set => Set("Cells", value); }
        public static bool Points { get => Get("Points", false); set => Set("Points", value); }

        public static PointColor Color
        {
            get => (PointColor)EditorPrefs.GetInt(Prefix + "Color", 0);
            set { EditorPrefs.SetInt(Prefix + "Color", (int)value); Invalidate(); }
        }

        /// <summary>Blob index of the node whose points are drawn, per graph.</summary>
        public static int PointNode { get; private set; } = -1;

        public static void ShowPoints(int node)
        {
            PointNode = node;
            Invalidate();
        }

        static bool Get(string key, bool fallback) => EditorPrefs.GetBool(Prefix + key, fallback);

        static void Set(string key, bool value)
        {
            EditorPrefs.SetBool(Prefix + key, value);
            Invalidate();
        }

        static readonly BoxMesh s_Debug = new BoxMesh(), s_Points = new BoxMesh();
        static readonly Dictionary<ProceduralWorld, Dictionary<ulong, bool>> s_Worlds = new Dictionary<ProceduralWorld, Dictionary<ulong, bool>>();
        static readonly Dictionary<ProceduralWorld, Action<AgesPcgEvent>> s_Hooks = new Dictionary<ProceduralWorld, Action<AgesPcgEvent>>();
        static readonly object s_Owner = new object();
        static readonly List<(Bounds box, bool busy)> s_CellBoxes = new List<(Bounds, bool)>();
        static Material s_Material;
        static bool s_Dirty = true;
        static double s_Next;

        public static int DebugBoxCount => s_Debug.Boxes;
        public static int PointCount => s_Points.Boxes;
        public static int CellCount => s_CellBoxes.Count;

        public static void Invalidate()
        {
            s_Dirty = true;
            s_Next = 0;
            SceneView.RepaintAll();
        }

        [InitializeOnLoadMethod]
        static void Hook()
        {
            SceneView.duringSceneGui += Draw;
            EditorApplication.update += Update;
            AssemblyReloadEvents.beforeAssemblyReload += () =>
            {
                Inspection.Release(s_Owner);
                s_Debug.Dispose();
                s_Points.Dispose();
                if (s_Material != null) Object.DestroyImmediate(s_Material);
            };
        }

        static void Update()
        {
            if (EditorApplication.timeSinceStartup < s_Next) return;
            s_Next = EditorApplication.timeSinceStartup + 0.5;
            Watch();
            bool changed = s_Dirty;
            Rebuild();
            if (changed) SceneView.RepaintAll();
        }

        /// <summary>Follows each world's batch events to learn which batches are debug boxes.</summary>
        public static void Watch()
        {
            foreach (var gone in s_Hooks.Keys.Where(w => w == null).ToList())
            {
                s_Hooks.Remove(gone);
                s_Worlds.Remove(gone);
                s_Dirty = true;
            }
            // The registry, not FindObjectsByType: that skips the DontSave world a scene
            // gets when it has none of its own.
            foreach (var world in ProceduralRegistry.Worlds.ToList())
            {
                if (world == null || !world.isActiveAndEnabled || s_Hooks.ContainsKey(world)) continue;
                var batches = new Dictionary<ulong, bool>();
                var owner = world;
                Action<AgesPcgEvent> hook = e =>
                {
                    if (e.kind == AgesPcgH.AGES_PCG_EVENT_NODE_ERROR) GraphDebug.NoteError(e.generator, e.node_index);
                    else if (e.kind == AgesPcgH.AGES_PCG_EVENT_BATCH_REMOVED)
                    {
                        if (batches.Remove(e.batch_id)) s_Dirty = true;
                    }
                    else if (e.kind == AgesPcgH.AGES_PCG_EVENT_BATCH_ADDED || e.kind == AgesPcgH.AGES_PCG_EVENT_BATCH_CHANGED)
                    {
                        if (owner.TryGetBatchInfo(e.batch_id, out var info) && info.kind == AgesPcgH.AGES_PCG_BATCH_DEBUG)
                        {
                            batches[e.batch_id] = true;
                            s_Dirty = true;
                        }
                    }
                };
                world.EventReceived += hook;
                s_Hooks[world] = hook;
                s_Worlds[world] = batches;
            }
        }

        public static void Rebuild()
        {
            if (!PcgSystem.Handle.IsAttached)
            {
                s_Debug.Clear();
                s_Points.Clear();
                s_CellBoxes.Clear();
                return;
            }
            if (s_Dirty)
            {
                s_Dirty = false;
                RebuildDebug();
            }
            var graph = Selected();
            var target = graph != null ? GraphDebug.Target(graph) : null;
            int cells = s_CellBoxes.Count;
            RebuildCells(target);
            if (cells != s_CellBoxes.Count) SceneView.RepaintAll();
            RebuildPoints(target);
        }

        /// <summary>The graph the overlay talks about: the selected generator's, else any.</summary>
        public static ProceduralGraphAsset Selected()
        {
            var selected = Selection.activeGameObject != null
                ? Selection.activeGameObject.GetComponentInParent<ProceduralGenerator>() : null;
            if (selected != null && selected.graph != null) return selected.graph;
            var any = GraphDebug.Generators(null).FirstOrDefault(g => g.graph != null);
            return any != null ? any.graph : null;
        }

        static void RebuildDebug()
        {
            s_Debug.Clear();
            if (!DebugBoxes) return;
            foreach (var pair in s_Worlds)
            {
                var world = pair.Key;
                if (world == null || !world.IsCreated) continue;
                foreach (var id in pair.Value.Keys.ToList())
                {
                    if (!world.TryGetBatchInfo(id, out var info)) continue;
                    if (s_Debug.Boxes + info.instance_count > MaxPoints) return;
                    AddBatch(world, id, info);
                }
            }
        }

        static void AddBatch(ProceduralWorld world, ulong id, in AgesPcgBatchInfo info)
        {
            int n = (int)info.instance_count, floats = (int)info.custom_float_count;
            if (n == 0) return;
            var transforms = new NativeArray<AgesTransform>(n, Allocator.Temp);
            var custom = new NativeArray<float>(n * floats, Allocator.Temp);
            var seeds = new NativeArray<int>(n, Allocator.Temp);
            var at = new AgesPcgDvec3 { x = world.origin.x, y = world.origin.y, z = world.origin.z };
            var customView = floats > 0
                ? new AgesView { data = custom.GetUnsafePtr(), count = (ulong)n, stride = (uint)(floats * 4) }
                : default;
            var seedView = new AgesView { data = seeds.GetUnsafePtr(), count = (ulong)n, stride = 4 };
            var transformView = new AgesView { data = transforms.GetUnsafePtr(), count = (ulong)n, stride = (uint)sizeof(AgesTransform) };
            uint read = 0;
            if (PcgSystem.Handle.Api.batch_read(PcgSystem.Handle.Context, world.Handle, id, 0, &at, transformView, customView,
                                                seedView, &read) >= 0)
            {
                // A node's debug flag writes half extents and a density; a Debug Points node
                // writes the full size and a colour.
                float size = floats == 1 ? 2 : 1;
                for (int i = 0; i < (int)read; i++)
                {
                    var t = transforms[i];
                    Color color = floats >= 4
                        ? new Color(custom[i * floats], custom[i * floats + 1], custom[i * floats + 2], 1)
                        : ColorOf(floats > 0 ? custom[i * floats] : 1, seeds[i]);
                    s_Debug.Add(new Vector3(t.pos.x, t.pos.y, t.pos.z), new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w),
                                new Vector3(t.scale.x, t.scale.y, t.scale.z) * size, color);
                }
            }
            transforms.Dispose();
            custom.Dispose();
            seeds.Dispose();
        }

        static Color ColorOf(float density, int seed)
        {
            if (Color == PointColor.Seed)
                return UnityEngine.Color.HSVToRGB((unchecked((uint)seed) * 2654435761u >> 8 & 0xFFFF) / 65535f, 0.8f, 1f);
            return UnityEngine.Color.Lerp(new Color(0.15f, 0.15f, 0.2f), UnityEngine.Color.white, Mathf.Clamp01(density));
        }

        static string s_PointKey;

        static void RebuildPoints(ProceduralGenerator target)
        {
            if (!Points || PointNode < 0 || target == null ||
                !Inspection.TryResolve(target, out var world, out var handle) || !world.TryGetInfo(target, out var info))
            {
                Inspection.Release(s_Owner);
                if (s_Points.Boxes > 0) { s_Points.Clear(); SceneView.RepaintAll(); }
                s_PointKey = null;
                return;
            }
            if (Inspection.Keep(s_Owner, handle, PointNode)) target.Regenerate();
            string key = $"{handle.id}/{PointNode}/{Color}/{info.last_generation_ns}/{info.cells_generated}/{info.state}";
            if (key == s_PointKey) return;
            s_PointKey = key;
            s_Points.Clear();
            var cells = Inspection.Cells(world, handle).Select(c => (AgesPcgCellKey?)c).ToList();
            if (cells.Count == 0) cells.Add(null);
            foreach (var cell in cells)
            {
                var items = Inspection.Data(handle, cell, PointNode);
                for (int data = 0; data < items.Count; data++)
                {
                    if (items[data].kind != AgesPcgH.AGES_PCG_DATA_POINT) continue;
                    long take = Math.Min(items[data].elements, MaxPoints - s_Points.Boxes);
                    foreach (var p in Inspection.Points(handle, cell, PointNode, data, take)) AddPoint(p, world.origin);
                    if (s_Points.Boxes >= MaxPoints) break;
                }
                if (s_Points.Boxes >= MaxPoints) break;
            }
            SceneView.RepaintAll();
        }

        static void AddPoint(AgesPcgPoint p, Vector3 origin)
        {
            var rotation = new Quaternion((float)p.transform.rot.x, (float)p.transform.rot.y,
                                          (float)p.transform.rot.z, (float)p.transform.rot.w);
            var scale = new Vector3((float)p.transform.scale.x, (float)p.transform.scale.y, (float)p.transform.scale.z);
            var local = new Vector3((float)(p.bounds_min.x + p.bounds_max.x), (float)(p.bounds_min.y + p.bounds_max.y),
                                    (float)(p.bounds_min.z + p.bounds_max.z)) * 0.5f;
            var size = new Vector3((float)(p.bounds_max.x - p.bounds_min.x), (float)(p.bounds_max.y - p.bounds_min.y),
                                   (float)(p.bounds_max.z - p.bounds_min.z));
            var center = new Vector3((float)p.transform.pos.x, (float)p.transform.pos.y, (float)p.transform.pos.z) - origin
                         + rotation * Vector3.Scale(local, scale);
            Color color = Color == PointColor.Own
                ? new Color((float)p.color[0], (float)p.color[1], (float)p.color[2], 1)
                : ColorOf(p.density, p.seed);
            s_Points.Add(center, rotation, Vector3.Scale(size, scale), color);
        }

        static void RebuildCells(ProceduralGenerator target)
        {
            s_CellBoxes.Clear();
            if (!Cells || target == null || !Inspection.TryResolve(target, out var world, out var handle) ||
                !world.TryGetInfo(target, out var info))
                return;
            var area = new Bounds(target.transform.position, Vector3.Scale(target.size, target.transform.lossyScale));
            bool busy = info.state != AgesPcgH.AGES_PCG_GEN_STATE_IDLE;
            foreach (var c in Inspection.Cells(world, handle))
            {
                if (c.grid_m == 0) { s_CellBoxes.Add((area, busy)); continue; }
                float g = c.grid_m;
                var min = new Vector3(c.x * g, 0, c.z * g) - world.origin;
                float height = area.size.y, y = area.min.y;
                if (target.grid3D) { height = g; y = c.y * g - world.origin.y; }
                s_CellBoxes.Add((new Bounds(new Vector3(min.x + g / 2, y + height / 2, min.z + g / 2),
                                            new Vector3(g, height, g)), busy));
            }
        }

        static void Draw(SceneView view)
        {
            if (SceneHighlight.Box is { } selected)
            {
                Handles.color = UnityEngine.Color.yellow;
                Handles.zTest = CompareFunction.Always;
                Handles.DrawWireCube(selected.center, selected.size);
            }
            Handles.zTest = CompareFunction.LessEqual;
            foreach (var (box, busy) in s_CellBoxes)
            {
                Handles.color = busy ? new Color(0.18f, 0.55f, 0.91f, 0.9f) : new Color(0.25f, 0.65f, 0.33f, 0.8f);
                Handles.DrawWireCube(box.center, box.size);
            }
            if (Event.current.type != EventType.Repaint) return;
            if (s_Material == null)
            {
                s_Material = new Material(Shader.Find("Hidden/Internal-Colored")) { hideFlags = HideFlags.HideAndDontSave };
                s_Material.SetInt("_ZWrite", 0);
            }
            if (DebugBoxes) s_Debug.Draw(s_Material);
            if (Points) s_Points.Draw(s_Material);
        }
    }
}
