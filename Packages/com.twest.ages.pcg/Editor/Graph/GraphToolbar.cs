// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.Toolbars;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Pcg.Editor
{
    /// <summary>What the toolbar and context menus do; also callable from tests.</summary>
    internal static class GraphActions
    {
        /// <summary>Saves the graph and reimports it; returns the imported asset.</summary>
        public static ProceduralGraphAsset Cook(Graph graph)
        {
            string path = GraphDatabase.GetGraphAssetPath(graph);
            if (string.IsNullOrEmpty(path)) return null;
            GraphDatabase.SaveGraph(graph);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            return AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(path);
        }

        public static string Summary(ProceduralGraphAsset asset)
        {
            var report = GraphImportReport.For(asset);
            if (report == null) return "Not cooked";
            int errors = report.diagnostics.Count(d => d.error);
            int warnings = report.diagnostics.Count - errors;
            return errors > 0 ? $"{errors} error(s), see the marked nodes"
                : warnings > 0 ? $"Cooked with {warnings} warning(s)"
                : "Cooked";
        }
    }

    internal abstract class GraphButton : EditorToolbarButton, IAccessContainerWindow
    {
        public EditorWindow containerWindow { get; set; }

        protected Graph Graph => (containerWindow as IGraphWindow)?.Graph;

        protected GraphButton(string label, string tip)
        {
            text = label;
            tooltip = tip;
            clicked += () =>
            {
                if (Graph != null) Run(Graph);
            };
        }

        protected abstract void Run(Graph graph);

        protected void Notify(string message) => containerWindow.ShowNotification(new GUIContent(message), 2);
    }

    [GraphToolbarElement("Ages.Pcg/Cook", typeof(ProceduralGraph), order: 100)]
    internal sealed class CookButton : GraphButton
    {
        public CookButton() : base("Cook", "Save and rebuild the runtime graph") { }

        protected override void Run(Graph graph) => Notify(GraphActions.Summary(GraphActions.Cook(graph)));
    }

    [GraphToolbarElement("Ages.Pcg/Generate", typeof(ProceduralGraph), order: 101)]
    internal sealed class GenerateButton : GraphButton
    {
        public GenerateButton() : base("Generate", "Cook, then regenerate the target generator") { }

        protected override void Run(Graph graph)
        {
            var asset = GraphActions.Cook(graph);
            var target = GraphDebug.Target(asset);
            if (target == null) { Notify("No generator in the open scene uses this graph"); return; }
            target.Regenerate();
            Notify($"Regenerating {target.name}");
        }
    }

    [GraphToolbarElement("Ages.Pcg/Target", typeof(ProceduralGraph), order: 102)]
    internal sealed class TargetDropdown : EditorToolbarDropdown, IAccessContainerWindow
    {
        public EditorWindow containerWindow { get; set; }

        public TargetDropdown()
        {
            text = "Target: none";
            tooltip = "The generator whose numbers the graph shows";
            clicked += Open;
            schedule.Execute(Show).Every(500);
        }

        ProceduralGraphAsset Asset => GraphDebug.AssetOf((containerWindow as IGraphWindow)?.Graph);

        void Show()
        {
            var target = GraphDebug.Target(Asset);
            text = target == null ? "Target: none" : "Target: " + target.name;
        }

        void Open()
        {
            var asset = Asset;
            var menu = new GenericMenu();
            var current = GraphDebug.Target(asset);
            foreach (var g in GraphDebug.Generators(asset))
            {
                var generator = g;
                menu.AddItem(new GUIContent(generator.name), generator == current, () =>
                {
                    GraphDebug.Pin(asset, generator);
                    EditorGUIUtility.PingObject(generator);
                    Show();
                });
            }
            if (menu.GetItemCount() == 0) menu.AddDisabledItem(new GUIContent("No generator uses this graph"));
            menu.DropDown(worldBound);
        }
    }

    [GraphToolbarElement("Ages.Pcg/Debug", typeof(ProceduralGraph), order: 103)]
    internal sealed class DebugToggle : EditorToolbarToggle
    {
        public DebugToggle()
        {
            text = "Debug";
            tooltip = "Show times and element counts on the graph";
            SetValueWithoutNotify(GraphDebug.Enabled);
            this.RegisterValueChangedCallback(e => GraphDebug.Enabled = e.newValue);
        }
    }

    [GraphToolbarElement("Ages.Pcg/Data", typeof(ProceduralGraph), order: 104)]
    internal sealed class DataButton : GraphButton
    {
        public DataButton() : base("Data", "Open the data inspector") { }

        protected override void Run(Graph graph) => DataInspectorWindow.Open(GraphDebug.AssetOf(graph));
    }

    [GraphToolbarElement("Ages.Pcg/Profiler", typeof(ProceduralGraph), order: 105)]
    internal sealed class ProfilerButton : GraphButton
    {
        public ProfilerButton() : base("Profiler", "Open the generation profiler") { }

        protected override void Run(Graph graph) => ProceduralProfilerWindow.Open(GraphDebug.AssetOf(graph));
    }

    [GraphToolbarElement("Ages.Pcg/Docs", typeof(ProceduralGraph), order: 106)]
    internal sealed class DocsButton : GraphButton
    {
        public DocsButton() : base("?", "Documentation") { }

        protected override void Run(Graph graph) => Ages.EditorKit.AgesDocs.Open(PcgEditorMenus.DocsUrl);
    }

    internal static class GraphMenus
    {
        [GraphMenu(typeof(ProceduralGraph))]
        static void Entries(GraphMenuContext context)
        {
            if (context.ClickedObject is not PcgNode node) return;
            var graph = context.Graph;
            context.AppendAction("Inspect data", () => DataInspectorWindow.Open(GraphDebug.AssetOf(graph), node.ID));
            context.AppendAction(node.Get<bool>(PcgNode.DebugOption) ? "Stop debug drawing" : "Debug draw",
                                 () => Toggle(node, PcgNode.DebugOption));
            context.AppendAction(node.Get<bool>(PcgNode.DisabledOption) ? "Enable" : "Disable",
                                 () => Toggle(node, PcgNode.DisabledOption));
            context.AppendSeparator("");
            AppendSelectors(context, node);
        }

        // Option fields cannot complete as you type, so the menu fills them instead.
        static void AppendSelectors(GraphMenuContext context, PcgNode node)
        {
            var names = new SortedSet<string>(Inspection.SeenAttributes, StringComparer.Ordinal);
            var report = GraphImportReport.For(GraphDebug.AssetOf(context.Graph));
            if (report != null)
                foreach (var text in report.names)
                    if (text.Length > 0 && text[0] != '$' && SelectorSyntax.Error(text) == null) names.Add(text);
            foreach (var option in node.NodeOptions)
            {
                if (option.DataType != typeof(string) || !option.Name.EndsWith("_sel", StringComparison.Ordinal)) continue;
                var target = option;
                foreach (var name in SelectorSyntax.Properties.Concat(names))
                {
                    string value = name;
                    context.AppendAction($"Set {target.DisplayName}/{value}", () =>
                    {
                        node.Graph.UndoBeginRecordGraph("Set " + target.DisplayName, new Node[] { node });
                        target.TrySetValue(value);
                        node.Graph.UndoEndRecordGraph();
                    });
                }
            }
        }

        static void Toggle(PcgNode node, string name)
        {
            var option = node.GetNodeOptionByName(name);
            node.Graph.UndoBeginRecordGraph("Toggle " + option.DisplayName, new Node[] { node });
            option.TrySetValue(!node.Get<bool>(name));
            node.Graph.UndoEndRecordGraph();
        }
    }
}
