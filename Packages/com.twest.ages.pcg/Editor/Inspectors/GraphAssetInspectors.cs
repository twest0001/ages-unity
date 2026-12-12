// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    /// <summary>The shared body of the graph inspectors.</summary>
    internal static class GraphSummary
    {
        public static void Open(ProceduralGraphAsset asset)
        {
            // A local subgraph is a sub-asset; opening the file's main asset opens the graph window.
            var main = AssetDatabase.LoadMainAssetAtPath(AssetDatabase.GetAssetPath(asset));
            if (main != null) AssetDatabase.OpenAsset(main);
        }

        public static VisualElement Build(ProceduralGraphAsset asset)
        {
            var root = new VisualElement();
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(() => Open(asset)) { text = "Open Graph" });
            buttons.Add(new Button(() => PcgEditorMenus.CreateGenerator(asset, Vector3.zero)) { text = "Add to Scene" });
            buttons.Add(new Button(() => DataInspectorWindow.Open(asset)) { text = "Data" });
            buttons.Add(new Button(() => ProceduralProfilerWindow.Open(asset)) { text = "Profiler" });
            root.Add(buttons);

            var stats = new StatsPanel();
            stats.Set("Nodes", asset.nodes.Length.ToString());
            stats.Set("Mesh entries", asset.meshes.Length.ToString());
            stats.Set("Prefab entries", asset.prefabs.Length.ToString());
            stats.Set("Runtime data", StatsPanel.Bytes(asset.blob?.Length ?? 0));
            root.Add(stats);

            if (asset.parameters.Length > 0)
            {
                var parameters = new AgesSection("Parameters", "pcg-graph-parameters");
                var list = new StatsPanel();
                foreach (var p in asset.parameters) list.Set(p.name, ParameterText(p));
                parameters.Add(list);
                root.Add(parameters);
            }

            var references = asset.meshes.Select(m => (Object)m.mesh).Concat(asset.prefabs.Select(p => (Object)p.prefab))
                                  .Concat(asset.subgraphs).Where(o => o != null).Distinct().ToList();
            if (references.Count > 0)
            {
                var uses = new AgesSection("Uses", "pcg-graph-uses", false);
                foreach (var o in references)
                {
                    var field = new ObjectField { objectType = o.GetType(), value = o };
                    field.SetEnabled(false);
                    var row = new VisualElement();
                    row.Add(field);
                    var target = o;
                    row.RegisterCallback<PointerDownEvent>(_ => EditorGUIUtility.PingObject(target));
                    uses.Add(row);
                }
                root.Add(uses);
            }
            return root;
        }

        public static string ParameterText(ProceduralGraphAsset.ParameterInfo p) => p.type switch
        {
            AgesPcgH.AGES_PCG_ATTR_BOOL => p.number.x != 0 ? "true" : "false",
            AgesPcgH.AGES_PCG_ATTR_VEC3 => ((Vector3)p.number).ToString(),
            AgesPcgH.AGES_PCG_ATTR_STRING => p.text,
            _ => Inspection.Number(p.number.x),
        };

        public static IEnumerable<AgesIssue> Issues(ProceduralGraphAsset asset)
        {
            var report = GraphImportReport.For(asset);
            if (report == null) yield break;
            foreach (var d in report.diagnostics)
            {
                var issue = d.error ? AgesIssue.Error(d.message, asset) : AgesIssue.Warning(d.message, asset);
                var node = d.node;
                if (node != default)
                    issue.WithFix("Open node", () =>
                    {
                        Open(asset);
                        // The window needs a frame to load before a node can pulse.
                        EditorApplication.delayCall += () => GraphDebug.Highlight(report.graphId, node);
                    });
                yield return issue;
            }
        }
    }

    [CustomEditor(typeof(ProceduralGraphAsset))]
    internal sealed class ProceduralGraphAssetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body) => body.Add(GraphSummary.Build((ProceduralGraphAsset)target));

        protected override IEnumerable<AgesIssue> Validate(Object target) => GraphSummary.Issues((ProceduralGraphAsset)target);
    }

    /// <summary>Shown above the imported object, where buttons stay enabled.</summary>
    [CustomEditor(typeof(ProceduralGraphImporter))]
    internal sealed class ProceduralGraphImporterEditor : ScriptedImporterEditor
    {
        public override bool showImportedObject => false;
        protected override bool needsApplyRevert => false;

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.style.backgroundColor = Color.clear;
            var asset = AssetDatabase.LoadAssetAtPath<ProceduralGraphAsset>(((ProceduralGraphImporter)target).assetPath);
            if (asset == null)
            {
                root.Add(new HelpBox("This graph did not import; see the Console.", HelpBoxMessageType.Error));
                return root;
            }
            root.Add(GraphSummary.Build(asset));
            var issues = new IssueList();
            issues.Set(GraphSummary.Issues(asset));
            root.Add(issues);
            return root;
        }
    }
}
