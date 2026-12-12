// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Stream.Editor
{
    /// <summary>The same state colours as the AGES stylesheet, for Handles and the map.</summary>
    internal static class CellColors
    {
        static bool Dark => EditorGUIUtility.isProSkin;
        static Color Hex(string dark, string light) =>
            ColorUtility.TryParseHtmlString(Dark ? dark : light, out var c) ? c : Color.gray;

        public static Color Ok => Hex("#5cc46a", "#2e8b3d");
        public static Color Busy => Hex("#4ea3ff", "#1f6fd1");
        public static Color Warn => Hex("#e8b33c", "#a8760a");
        public static Color Off => Hex("#7a7a7a", "#8a8a8a");
        public static Color Proxy => Hex("#cc79a7", "#a24d7e");

        static readonly string[] s_Plot = { "#56b4e9", "#e69f00", "#009e73", "#f0e442", "#cc79a7", "#d55e00" };

        public static Color LayerSet(int[] layers)
        {
            if (layers == null || layers.Length == 0) return Off;
            uint h = 2166136261;
            foreach (int l in layers) h = (h ^ (uint)l) * 16777619;
            ColorUtility.TryParseHtmlString(s_Plot[h % s_Plot.Length], out var c);
            return c;
        }

        public static Color State(in AgesStreamCellRuntime r, StreamLayerState content)
        {
            if (r.pending_op != 0) return Busy;
            if ((r.flags & AgesStreamH.AGES_STREAM_CELLRT_PROXY_SHOWN) != 0) return Proxy;
            if (content == StreamLayerState.Activated) return Ok;
            if (content == StreamLayerState.Loaded) return Color.Lerp(Ok, Off, 0.6f);
            return r.wanted > 0 ? Warn : Off;
        }
    }

    public enum CellColourMode { State, LayerSet }

    /// <summary>What the cell view draws and which cells are picked. Per user, not saved in the project.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class CellViewState
    {
        /// <summary>A splitter preview, drawn instead of a saved layout until cleared.</summary>
        public static StreamingLayout Preview;

        const string Prefs = "Ages.Stream.CellView.";

        public static bool Draw
        {
            get => EditorPrefs.GetBool(Prefs + "draw", false);
            set { EditorPrefs.SetBool(Prefs + "draw", value); SceneView.RepaintAll(); }
        }
        public static bool ShowRanges
        {
            get => EditorPrefs.GetBool(Prefs + "ranges", true);
            set { EditorPrefs.SetBool(Prefs + "ranges", value); SceneView.RepaintAll(); }
        }
        public static bool Labels
        {
            get => EditorPrefs.GetBool(Prefs + "labels", false);
            set { EditorPrefs.SetBool(Prefs + "labels", value); SceneView.RepaintAll(); }
        }
        public static CellColourMode ColourBy
        {
            get => (CellColourMode)EditorPrefs.GetInt(Prefs + "colour", 0);
            set { EditorPrefs.SetInt(Prefs + "colour", (int)value); SceneView.RepaintAll(); }
        }
        public static bool PickCells
        {
            get => EditorPrefs.GetBool(Prefs + "pick", false);
            set { EditorPrefs.SetBool(Prefs + "pick", value); SceneView.RepaintAll(); }
        }
        /// <summary>Grid index drawn, or -1 for every non-proxy grid.</summary>
        public static int Grid
        {
            get => SessionState.GetInt(Prefs + "grid", -1);
            set { SessionState.SetInt(Prefs + "grid", value); SceneView.RepaintAll(); }
        }
        /// <summary>Level drawn, or -1 for all.</summary>
        public static int Level
        {
            get => SessionState.GetInt(Prefs + "level", -1);
            set { SessionState.SetInt(Prefs + "level", value); SceneView.RepaintAll(); }
        }
        public static readonly SortedSet<int> Selected = new SortedSet<int>();

        public static bool Shows(StreamingLayout layout, CellEntry c)
        {
            if (c.bounds.size == Vector3.zero) return false;
            int g = Grid;
            if (g >= 0 ? c.grid != g : c.grid < layout.grids.Count && layout.grids[c.grid].isProxyGrid) return false;
            return Level < 0 || c.level == Level;
        }

        /// <summary>The layout to look at: a selected one, else the open scenes' streaming world's.</summary>
        public static StreamingLayout CurrentLayout(out StreamingWorld world)
        {
            world = StreamingWorld.Live.FirstOrDefault(w => w != null && w.IsCreated);
            if (world != null) return world.layout;
            if (Preview != null) return Preview;
            if (Selection.activeObject is StreamingLayout selected) return selected;
            var found = UnityEngine.Object.FindFirstObjectByType<StreamingWorld>();
            return found != null ? found.layout : null;
        }

        /// <summary>Opens the cell scenes additively (edit mode). Returns how many were opened.</summary>
        public static int Open(StreamingLayout layout, IEnumerable<int> cells)
        {
            if (EditorApplication.isPlaying) return 0;
            int n = 0;
            foreach (int i in cells)
            {
                if (i < 0 || i >= layout.cells.Count) continue;
                string path = layout.cells[i].scenePath;
                if (string.IsNullOrEmpty(path) || SceneManager.GetSceneByPath(path).isLoaded) continue;
                if (AssetDatabase.LoadAssetAtPath<SceneAsset>(path) == null) continue;
                var scene = EditorSceneManager.OpenScene(path, OpenSceneMode.Additive);
                foreach (var root in scene.GetRootGameObjects())
                    if (root.name == CellLoaderBase.RootName) root.SetActive(true); // for editing; not saved unless you save
                n++;
            }
            return n;
        }

        /// <summary>Closes open cell scenes that have no unsaved changes. Returns how many stayed (dirty).</summary>
        public static int CloseCells(StreamingLayout layout)
        {
            var paths = new HashSet<string>(layout.cells.Select(c => c.scenePath));
            int dirty = 0;
            for (int i = SceneManager.sceneCount - 1; i >= 0; i--)
            {
                var s = SceneManager.GetSceneAt(i);
                if (!paths.Contains(s.path)) continue;
                if (s.isDirty) dirty++;
                else if (SceneManager.sceneCount > 1) EditorSceneManager.CloseScene(s, true);
            }
            return dirty;
        }

        /// <summary>Cells whose bounds touch the selected GameObjects, on the shown grid and level.</summary>
        public static List<int> CellsTouchingSelection(StreamingLayout layout)
        {
            var result = new List<int>(Selected);
            foreach (var go in Selection.gameObjects)
            {
                var bounds = new Bounds(go.transform.position, Vector3.zero);
                foreach (var r in go.GetComponentsInChildren<Renderer>()) bounds.Encapsulate(r.bounds);
                for (int i = 0; i < layout.cells.Count; i++)
                {
                    var c = layout.cells[i];
                    if (!Shows(layout, c)) continue;
                    var b = c.bounds;
                    if (bounds.max.x < b.min.x || bounds.min.x > b.max.x || bounds.max.z < b.min.z || bounds.min.z > b.max.z) continue;
                    if (!result.Contains(i)) result.Add(i);
                }
            }
            return result;
        }
    }

    /// <summary>Scene view drawing of the cells (edit mode: by layer set; with a live world: by state).</summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class CellViewDrawer
    {
        static NativeArray<AgesStreamCellRuntime> s_Runtime;

        static CellViewDrawer()
        {
            SceneView.duringSceneGui += Draw;
            AssemblyReloadEvents.beforeAssemblyReload += () => { if (s_Runtime.IsCreated) s_Runtime.Dispose(); };
        }

        static void Draw(SceneView view)
        {
            if (!CellViewState.Draw) return;
            var layout = CellViewState.CurrentLayout(out var world);
            if (layout == null) return;
            bool live = world != null && world.IsCreated;
            if (live)
            {
                if (!s_Runtime.IsCreated || s_Runtime.Length != layout.cells.Count)
                {
                    if (s_Runtime.IsCreated) s_Runtime.Dispose();
                    s_Runtime = new NativeArray<AgesStreamCellRuntime>(layout.cells.Count, Allocator.Persistent);
                }
                world.ReadCells(s_Runtime);
            }

            bool pick = CellViewState.PickCells;
            var frustum = view.camera != null ? GeometryUtility.CalculateFrustumPlanes(view.camera) : null;
            var corners = new Vector3[4];
            for (int i = 0; i < layout.cells.Count; i++)
            {
                var c = layout.cells[i];
                if (!CellViewState.Shows(layout, c)) continue;
                var b = c.bounds;
                float y = c.grid < layout.grids.Count ? layout.grids[c.grid].origin.y : 0;
                var flat = new Bounds(new Vector3(b.center.x, y, b.center.z), new Vector3(b.size.x, 1, b.size.z));
                if (frustum != null && !GeometryUtility.TestPlanesAABB(frustum, flat)) continue;
                corners[0] = new Vector3(b.min.x, y, b.min.z);
                corners[1] = new Vector3(b.min.x, y, b.max.z);
                corners[2] = new Vector3(b.max.x, y, b.max.z);
                corners[3] = new Vector3(b.max.x, y, b.min.z);
                var color = live && CellViewState.ColourBy == CellColourMode.State
                    ? CellColors.State(s_Runtime[i], world.GetCellState(i)) : CellColors.LayerSet(c.layers);
                bool selected = CellViewState.Selected.Contains(i);
                var fill = new Color(color.r, color.g, color.b, selected ? 0.35f : live ? 0.12f : 0.05f);
                Handles.DrawSolidRectangleWithOutline(corners, fill, selected ? Color.white : color);
                float height = c.bounds.max.y - y;
                if (selected && height > 0 && height < b.size.x * 4)
                {
                    Handles.color = Color.white;
                    Handles.DrawWireCube(new Vector3(b.center.x, y + height * 0.5f, b.center.z), new Vector3(b.size.x, height, b.size.z));
                }
                if (CellViewState.Labels && HandleUtility.GetHandleSize(new Vector3(b.center.x, y, b.center.z)) < b.size.x * 0.5f)
                    Handles.Label(new Vector3(b.center.x, y, b.center.z), $"{c.key:x16}\nL{c.level}");

                if (!pick) continue;
                var centre = new Vector3(b.center.x, y, b.center.z);
                float size = HandleUtility.GetHandleSize(centre) * 0.08f;
                if (Handles.Button(centre, Quaternion.LookRotation(Vector3.up), size, size * 1.5f, Handles.RectangleHandleCap))
                {
                    if (!CellViewState.Selected.Remove(i)) CellViewState.Selected.Add(i);
                }
            }

            if (!CellViewState.ShowRanges || !live) return;
            foreach (var s in world.LastSources)
            {
                var p = new Vector3(s.position.x, s.position.y, s.position.z);
                for (int g = 0; g < layout.grids.Count; g++)
                {
                    if (CellViewState.Grid >= 0 ? g != CellViewState.Grid : layout.grids[g].isProxyGrid) continue;
                    Handles.color = CellColors.Busy;
                    Handles.DrawWireDisc(p, Vector3.up, layout.grids[g].loadingRange);
                }
            }
        }
    }
}
