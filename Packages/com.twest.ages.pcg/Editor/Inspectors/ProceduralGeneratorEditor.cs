// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    /// <summary>A wire box of <c>size</c> with drag handles, in the object's local space.</summary>
    internal static class SizeHandle
    {
        public static void Draw(Component component, Vector3 size, BoxBoundsHandle handle, Action<Vector3, Vector3> apply)
        {
            using (new Handles.DrawingScope(new Color(0.35f, 0.8f, 0.55f), component.transform.localToWorldMatrix))
            {
                handle.center = Vector3.zero;
                handle.size = size;
                EditorGUI.BeginChangeCheck();
                handle.DrawHandle();
                if (!EditorGUI.EndChangeCheck()) return;
                apply(handle.size, handle.center);
            }
        }
    }

    [CustomEditor(typeof(ProceduralGenerator)), CanEditMultipleObjects]
    internal sealed class ProceduralGeneratorEditor : AgesInspector
    {
        readonly BoxBoundsHandle _box = new BoxBoundsHandle();
        VisualElement _parameters;
        StatusChip _state;

        ProceduralGenerator Generator => (ProceduralGenerator)target;
        IEnumerable<ProceduralGenerator> Targets => targets.Cast<ProceduralGenerator>();

        protected override void BuildHeader(VisualElement header)
        {
            _state = new StatusChip(AgesStatus.Off, "not registered");
            header.Add(_state);
        }

        protected override void BuildBody(VisualElement body)
        {
            var graph = Field("graph");
            body.Add(graph);
            var graphRow = new VisualElement();
            graphRow.AddToClassList("ages-row");
            var open = new Button(() => { if (Generator.graph != null) GraphSummary.Open(Generator.graph); }) { text = "Open Graph" };
            var create = new Button(CreateGraph) { text = "New Graph", tooltip = "Create a starter graph and assign it" };
            graphRow.Add(open);
            graphRow.Add(create);
            body.Add(graphRow);
            body.Add(new AgesPresetBar(PcgEditorMenus.Package));

            var actions = new VisualElement();
            actions.AddToClassList("ages-row");
            void Action(string text, string tip, Action<ProceduralGenerator> run) => actions.Add(
                new Button(() => { foreach (var g in Targets) run(g); }) { text = text, tooltip = tip });
            Action("Generate", "Generate missing cells", g => g.Generate());
            Action("Cleanup", "Remove all output", g => g.Cleanup());
            Action("Refresh", "Regenerate cells that edits touched", g => g.Refresh());
            Action("Regenerate", "Regenerate everything", g => g.Regenerate());
            body.Add(actions);

            var area = new AgesSection("Area", "pcg-generator-area");
            area.Add(Field("size"));
            area.Add(Field("seed"));
            body.Add(area);

            var cells = new AgesSection("Cells", "pcg-generator-cells");
            cells.Add(Field("partitioned"));
            var gridSize = Field("gridSize");
            var grid3D = Field("grid3D");
            cells.Add(gridSize);
            cells.Add(grid3D);
            body.Add(cells);

            var generation = new AgesSection("Generation", "pcg-generator-generation");
            generation.Add(Field("generateOnLoad"));
            generation.Add(Field("autoRefresh"));
            generation.Add(Field("runtimeGeneration"));
            var radius = Field("generationRadiusScale");
            var cleanup = Field("cleanupRadiusScale");
            generation.Add(radius);
            generation.Add(cleanup);
            body.Add(generation);

            var parameters = new AgesSection("Graph parameters", "pcg-generator-parameters");
            _parameters = new VisualElement();
            parameters.Add(_parameters);
            body.Add(parameters);

            var statistics = new AgesSection("Statistics", "pcg-generator-statistics");
            var stats = new StatsPanel();
            statistics.Add(stats);
            var tools = new VisualElement();
            tools.AddToClassList("ages-row");
            tools.Add(new Button(() => DataInspectorWindow.Open(Generator.graph)) { text = "Data Inspector" });
            tools.Add(new Button(() => ProceduralProfilerWindow.Open(Generator.graph)) { text = "Profiler" });
            statistics.Add(tools);
            body.Add(statistics);

            void Update()
            {
                if (target == null) return;
                bool partitioned = Generator.partitioned;
                gridSize.style.display = grid3D.style.display = partitioned ? DisplayStyle.Flex : DisplayStyle.None;
                radius.style.display = cleanup.style.display = Generator.runtimeGeneration ? DisplayStyle.Flex : DisplayStyle.None;
                open.SetEnabled(Generator.graph != null);
                create.style.display = Generator.graph == null ? DisplayStyle.Flex : DisplayStyle.None;
                if (!Generator.isActiveAndEnabled || !Generator.TryGetInfo(out var info))
                {
                    _state.Set(AgesStatus.Off, "not registered");
                    return;
                }
                bool idle = info.state == AgesPcgH.AGES_PCG_GEN_STATE_IDLE;
                _state.Set(info.error_count > 0 ? AgesStatus.Error : idle ? AgesStatus.Ok : AgesStatus.Busy,
                           info.error_count > 0 ? $"{info.error_count} node errors" : idle ? "idle" : "generating");
                stats.Set("Cells", $"{info.cells_generated:N0} generated, {info.cells_queued:N0} queued, {info.cells_dirty:N0} dirty");
                stats.Set("Instances", $"{info.instance_count:N0} in {info.batch_count:N0} batches");
                stats.Set("Last generation", Inspection.Number(info.last_generation_ns / 1e6) + " ms");
            }

            Update();
            body.schedule.Execute(Update).Every(500);
            BuildParameters();
            body.TrackPropertyValue(serializedObject.FindProperty("graph"), _ => { BuildParameters(); Revalidate(); });
            Undo.undoRedoPerformed += BuildParameters;
            body.RegisterCallback<DetachFromPanelEvent>(_ => Undo.undoRedoPerformed -= BuildParameters);
        }

        void CreateGraph()
        {
            var asset = GraphTemplates.CreateStarterInAssets(Generator.name);
            serializedObject.Update();
            serializedObject.FindProperty("graph").objectReferenceValue = asset;
            serializedObject.ApplyModifiedProperties();
            EditorGUIUtility.PingObject(asset);
        }

        // Override rows: a tick to override, then the value, which shows the graph's default until ticked.
        void BuildParameters()
        {
            if (_parameters == null || target == null) return;
            _parameters.Clear();
            var graph = Generator.graph;
            if (targets.Length > 1)
            {
                _parameters.Add(Field("overrides"));
                return;
            }
            if (graph == null || graph.parameters.Length == 0)
            {
                var none = new Label(graph == null ? "No graph." : "The graph has no parameters. Add variables on its Blackboard.");
                none.AddToClassList("ages-muted");
                _parameters.Add(none);
                return;
            }
            foreach (var parameter in graph.parameters) _parameters.Add(Row(parameter));
        }

        ParameterOverride Find(string name) => Generator.overrides.FirstOrDefault(o => o.name == name);

        VisualElement Row(ProceduralGraphAsset.ParameterInfo parameter)
        {
            var current = Find(parameter.name);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var enabled = new Toggle { value = current != null && current.enabled, tooltip = "Override the graph's value" };
            row.Add(enabled);

            Vector4 number = current?.number ?? parameter.number;
            string text = current != null ? current.text : parameter.text;
            string label = ObjectNames.NicifyVariableName(parameter.name);

            void Write(Vector4 n, string t)
            {
                AgesUndo.Modify(Generator, "Override " + parameter.name, () =>
                {
                    var o = Find(parameter.name);
                    if (o == null) Generator.overrides.Add(o = new ParameterOverride { name = parameter.name });
                    o.type = parameter.type;
                    o.enabled = true;
                    o.number = n;
                    o.text = t;
                });
                enabled.SetValueWithoutNotify(true);
                Revalidate();
            }

            VisualElement value;
            switch (parameter.type)
            {
                case AgesPcgH.AGES_PCG_ATTR_BOOL:
                {
                    var f = new Toggle(label) { value = number.x != 0 };
                    f.RegisterValueChangedCallback(e => Write(new Vector4(e.newValue ? 1 : 0, 0), text));
                    value = f;
                    break;
                }
                case AgesPcgH.AGES_PCG_ATTR_I32:
                {
                    var f = new IntegerField(label) { value = Mathf.RoundToInt(number.x), isDelayed = true };
                    f.RegisterValueChangedCallback(e => Write(new Vector4(e.newValue, 0), text));
                    value = f;
                    break;
                }
                case AgesPcgH.AGES_PCG_ATTR_VEC3:
                {
                    var f = new Vector3Field(label) { value = (Vector3)number };
                    f.RegisterValueChangedCallback(e => Write(e.newValue, text));
                    value = f;
                    break;
                }
                case AgesPcgH.AGES_PCG_ATTR_STRING:
                {
                    var f = new TextField(label) { value = text ?? "", isDelayed = true };
                    f.RegisterValueChangedCallback(e => Write(number, text = e.newValue));
                    value = f;
                    break;
                }
                default:
                {
                    var f = new FloatField(label) { value = number.x };
                    f.RegisterValueChangedCallback(e => Write(new Vector4(e.newValue, 0), text));
                    value = f;
                    break;
                }
            }
            value.AddToClassList("ages-grow");
            value.AddToClassList(BaseField<float>.alignedFieldUssClassName);
            value.style.opacity = enabled.value ? 1 : 0.55f;
            row.Add(value);

            enabled.RegisterValueChangedCallback(e =>
            {
                if (e.newValue) Write(number, text);
                else
                    AgesUndo.Modify(Generator, "Remove override " + parameter.name,
                                    () => Generator.overrides.RemoveAll(o => o.name == parameter.name));
                BuildParameters();
                Revalidate();
            });
            return row;
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var g = (ProceduralGenerator)target;
            if (g.graph == null)
            {
                yield return AgesIssue.Warning("No graph is assigned, so nothing is generated.", g)
                    .WithFix("New Graph", () =>
                    {
                        var asset = GraphTemplates.CreateStarterInAssets(g.name);
                        AgesUndo.Modify(g, "Assign graph", () => g.graph = asset);
                        BuildParameters();
                    });
                yield break;
            }
            if (g.size.x == 0 || g.size.y == 0 || g.size.z == 0)
                yield return AgesIssue.Error("Size has a zero component, so the generator covers no space.", g)
                    .WithFix("Use 100 m", () => AgesUndo.Modify(g, "Set size", () => g.size = new Vector3(100, 100, 100)));
            var report = GraphImportReport.For(g.graph);
            if (report != null && report.diagnostics.Any(d => d.error))
                yield return AgesIssue.Error("The graph has errors; the nodes concerned do nothing.", g.graph)
                    .WithFix("Open Graph", () => GraphSummary.Open(g.graph));
            if (g.partitioned && g.gridSize != 0 && (g.gridSize < 0 || !Mathf.IsPowerOfTwo(g.gridSize)))
                yield return AgesIssue.Error("Cell size must be a power of two in meters, or 0 for the graph's default.", g)
                    .WithFix("Round", () => AgesUndo.Modify(g, "Round cell size",
                        () => g.gridSize = Mathf.NextPowerOfTwo(Mathf.Max(1, g.gridSize))));
            var stale = g.overrides.Where(o => g.graph.parameters.All(p => p.name != o.name)).Select(o => o.name).ToList();
            if (stale.Count > 0)
                yield return AgesIssue.Warning($"Overrides for parameters the graph no longer has: {string.Join(", ", stale)}.", g)
                    .WithFix("Remove", () =>
                    {
                        AgesUndo.Modify(g, "Remove stale overrides", () => g.overrides.RemoveAll(o => stale.Contains(o.name)));
                        BuildParameters();
                    });
            if (g.runtimeGeneration && Object.FindAnyObjectByType<GenerationSource>() == null)
            {
                var issue = AgesIssue.Warning("Runtime generation needs a Generation Source (on the camera or player).", g);
                if (Camera.main != null)
                    issue.WithFix("Add to Main Camera", () => Undo.AddComponent<GenerationSource>(Camera.main.gameObject));
                yield return issue;
            }
        }

        void OnSceneGUI()
        {
            var g = Generator;
            SizeHandle.Draw(g, g.size, _box, (size, center) =>
            {
                Undo.RecordObjects(new Object[] { g, g.transform }, "Resize generator");
                g.size = size;
                g.transform.position = g.transform.TransformPoint(center);
            });
        }
    }
}
