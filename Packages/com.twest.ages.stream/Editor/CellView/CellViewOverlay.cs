// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>The Scene view overlay that controls the cell view.</summary>
    [Overlay(typeof(SceneView), Id, "Streaming Cells")]
    public sealed class CellViewOverlay : Overlay
    {
        public const string Id = "ages-stream-cells";
        Label _info;

        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.style.minWidth = 200;

            var draw = new Toggle("Draw cells") { value = CellViewState.Draw };
            draw.RegisterValueChangedCallback(e => CellViewState.Draw = e.newValue);
            root.Add(draw);
            var grid = new PopupField<string>("Grid", new List<string> { "All" }, 0);
            grid.RegisterValueChangedCallback(_ => CellViewState.Grid = grid.index - 1);
            root.Add(grid);
            var level = new PopupField<string>("Level", new List<string> { "All" }, 0);
            level.RegisterValueChangedCallback(_ => CellViewState.Level = level.index <= 0 ? -1 : int.Parse(level.value));
            root.Add(level);
            var colour = new EnumField("Colour", CellViewState.ColourBy) { tooltip = "State needs a running world; without one cells show their layer set." };
            colour.RegisterValueChangedCallback(e => CellViewState.ColourBy = (CellColourMode)e.newValue);
            root.Add(colour);
            var labels = new Toggle("Labels") { value = CellViewState.Labels };
            labels.RegisterValueChangedCallback(e => CellViewState.Labels = e.newValue);
            root.Add(labels);
            var ranges = new Toggle("Loading ranges") { value = CellViewState.ShowRanges, tooltip = "In Play mode: a circle of each grid's range around every source." };
            ranges.RegisterValueChangedCallback(e => CellViewState.ShowRanges = e.newValue);
            root.Add(ranges);
            var pick = new Toggle("Click to pick") { value = CellViewState.PickCells, tooltip = "Click a cell's centre to add or remove it from the picked set." };
            pick.RegisterValueChangedCallback(e => CellViewState.PickCells = e.newValue);
            root.Add(pick);

            root.Add(new Button(OpenCells) { text = "Open cells in selection", tooltip = "Opens the picked cells, and cells touching the selected objects, as additive scenes (Edit mode)." });
            root.Add(new Button(CloseCells) { text = "Close cell scenes" });
            _info = new Label();
            _info.AddToClassList("ages-muted");
            _info.AddToClassList("ages-wrap-text");
            root.Add(_info);

            void Refresh()
            {
                var layout = CellViewState.CurrentLayout(out var world);
                var grids = new List<string> { "All" };
                var levels = new List<string> { "All" };
                if (layout != null)
                {
                    grids.AddRange(layout.grids.Select(g => g.name));
                    levels.AddRange(layout.cells.Select(c => c.level).Where(l => l != int.MaxValue).Distinct().OrderBy(l => l).Select(l => l.ToString()));
                }
                grid.choices = grids;
                grid.SetValueWithoutNotify(grids[Mathf.Clamp(CellViewState.Grid + 1, 0, grids.Count - 1)]);
                level.choices = levels;
                string current = CellViewState.Level.ToString();
                level.SetValueWithoutNotify(levels.Contains(current) ? current : "All");
                _info.text = layout == null
                    ? "Open a scene with a Streaming World, or select a Streaming Layout."
                    : $"{layout.name}: {layout.cells.Count} cells, {CellViewState.Selected.Count} picked.";
            }
            Refresh();
            root.schedule.Execute(Refresh).Every(500);
            return root;
        }

        [MenuItem("Tools/AGES/World Streaming/Open Cells in Selection")]
        static void OpenCells()
        {
            var layout = CellViewState.CurrentLayout(out _);
            if (layout == null || EditorApplication.isPlaying) return;
            var cells = CellViewState.CellsTouchingSelection(layout);
            int opened = CellViewState.Open(layout, cells);
            SceneView.lastActiveSceneView?.ShowNotification(new GUIContent(
                cells.Count == 0 ? "Pick cells or select objects first" : $"Opened {opened} cell scene(s)"));
        }

        static void CloseCells()
        {
            var layout = CellViewState.CurrentLayout(out _);
            if (layout == null) return;
            int dirty = CellViewState.CloseCells(layout);
            if (dirty > 0) SceneView.lastActiveSceneView?.ShowNotification(new GUIContent($"{dirty} changed cell scene(s) kept open"));
        }
    }
}
