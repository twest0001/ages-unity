// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Pcg.Editor
{
    /// <summary>Scene view panel for what the procedural system draws.</summary>
    [Overlay(typeof(SceneView), "ages-pcg-overlay", "AGES Procedural", defaultDisplay = true)]
    internal sealed class ProceduralOverlay : Overlay, ITransientOverlay
    {
        public bool visible => Object.FindAnyObjectByType<ProceduralGenerator>() != null;

        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement();
            root.style.minWidth = 210;

            VisualElement Check(string label, bool value, System.Action<bool> set, string tip)
            {
                var toggle = new Toggle(label) { value = value, tooltip = tip };
                toggle.RegisterValueChangedCallback(e => set(e.newValue));
                root.Add(toggle);
                return toggle;
            }

            Check("Debug boxes", SceneDrawing.DebugBoxes, v => SceneDrawing.DebugBoxes = v, "Nodes with Debug draw on");
            Check("Cells", SceneDrawing.Cells, v => SceneDrawing.Cells = v, "Generated cells of the selected generator");
            Check("Points", SceneDrawing.Points, v => SceneDrawing.Points = v, "Points one node produced");

            var nodes = new PopupField<int>("Node", new List<int> { -1 }, 0, NodeName, NodeName);
            nodes.RegisterValueChangedCallback(e => SceneDrawing.ShowPoints(e.newValue));
            root.Add(nodes);

            var color = new EnumField("Colour by", SceneDrawing.Color);
            color.RegisterValueChangedCallback(e => SceneDrawing.Color = (PointColor)e.newValue);
            root.Add(color);

            var count = new Label();
            count.AddToClassList("unity-label");
            root.Add(count);

            root.schedule.Execute(() =>
            {
                var graph = SceneDrawing.Selected();
                var choices = new List<int> { -1 };
                if (graph != null) choices.AddRange(graph.nodes.Select(n => n.nodeIndex).Where(i => i >= 0).OrderBy(i => i));
                nodes.choices = choices;
                nodes.SetValueWithoutNotify(choices.Contains(SceneDrawing.PointNode) ? SceneDrawing.PointNode : -1);
                nodes.SetEnabled(SceneDrawing.Points);
                var parts = new List<string>();
                if (SceneDrawing.DebugBoxes && SceneDrawing.DebugBoxCount > 0) parts.Add($"{SceneDrawing.DebugBoxCount:N0} boxes");
                if (SceneDrawing.Points) parts.Add($"{SceneDrawing.PointCount:N0} points");
                if (SceneDrawing.Cells) parts.Add($"{SceneDrawing.CellCount:N0} cells");
                count.text = string.Join(" · ", parts);
            }).Every(500);
            return root;
        }

        static string NodeName(int index)
        {
            var graph = SceneDrawing.Selected();
            return index >= 0 && graph != null ? $"{index}: {GraphImportReport.TitleOf(graph, index)}" : "choose a node";
        }
    }
}
