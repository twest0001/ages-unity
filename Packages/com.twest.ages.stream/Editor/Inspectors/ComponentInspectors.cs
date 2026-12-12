// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Stream.Editor
{
    /// <summary>Common to the small authoring components: what it does and where it landed.</summary>
    internal abstract class StreamComponentEditor : AgesInspector
    {
        protected abstract string Help { get; }

        protected override void BuildBody(VisualElement body)
        {
            var help = new Label(Help);
            help.AddToClassList("ages-muted");
            help.AddToClassList("ages-wrap-text");
            body.Add(help);
            AddFields(body);
            if (targets.Length == 1) body.Add(SplitInfo.CellRow(((Component)target).gameObject));
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => StreamingValidation.Component((Component)target);
    }

    [CustomEditor(typeof(StreamUnit)), CanEditMultipleObjects]
    internal sealed class StreamUnitEditor : StreamComponentEditor
    {
        protected override string Help => "This object and its children stream as one unit, separately from its parent.";
    }

    [CustomEditor(typeof(StreamAlwaysLoaded)), CanEditMultipleObjects]
    internal sealed class StreamAlwaysLoadedEditor : StreamComponentEditor
    {
        protected override string Help => "Stays loaded wherever the sources are (managers, sky, things found by script).";
    }

    [CustomEditor(typeof(StreamLayerMember)), CanEditMultipleObjects]
    internal sealed class StreamLayerMemberEditor : StreamComponentEditor
    {
        protected override string Help => "Puts the unit into layers that gameplay can switch. Drop a Stream Layer on an object to add it here.";
    }

    [CustomEditor(typeof(StreamGridOverride)), CanEditMultipleObjects]
    internal sealed class StreamGridOverrideEditor : StreamComponentEditor
    {
        protected override string Help => "Grid and proxy layer by index in the Streaming Settings; -1 = default grid, or no proxy.";
    }

    [CustomEditor(typeof(StreamProxy)), CanEditMultipleObjects]
    internal sealed class StreamProxyEditor : StreamComponentEditor
    {
        protected override string Help => "A baked proxy. Written by Build Proxies; the world shows it while its source cell is not visible.";

        protected override void BuildBody(VisualElement body)
        {
            base.BuildBody(body);
            body.Query<PropertyField>().ForEach(f => f.SetEnabled(false));
        }
    }

    [CustomEditor(typeof(StreamingWorld))]
    internal sealed class StreamingWorldEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var world = (StreamingWorld)target;
            body.Add(new NativeLibraryStatus("stream", "com.twest.ages.stream", compact: true));
            body.Add(Field("layout"));
            body.Add(Field("loaderMode"));
            body.Add(Field("executionBudgetMs", "Execution budget (ms)"));
            body.Add(Field("cameraFallback", "Main camera as source"));
            var config = new AgesSection("Config overrides", "stream.world.config", false);
            config.Add(Field("config"));
            body.Add(config);
            var advanced = new AgesSection("Advanced", "stream.world.advanced", false);
            advanced.Add(Field("autoUpdate"));
            advanced.Add(Field("waitOnBlocking"));
            advanced.Add(Field("lowPerformance"));
            body.Add(advanced);

            var live = new VisualElement();
            var chips = new VisualElement();
            chips.AddToClassList("ages-row");
            chips.AddToClassList("ages-wrap");
            var perf = new StatusChip();
            var blocking = new StatusChip();
            chips.Add(perf);
            chips.Add(blocking);
            live.Add(chips);
            var stats = new StatsPanel();
            live.Add(stats);
            live.Add(new Button(StreamingDebuggerWindow.Open) { text = "Open debugger" });
            body.Add(live);
            Action refresh = () =>
            {
                bool running = world != null && world.IsCreated;
                live.style.display = running ? DisplayStyle.Flex : DisplayStyle.None;
                if (!running) return;
                var r = world.LastResult;
                string[] names = { "Good", "Slow", "Critical", "Immediate" };
                perf.Set(r.performance == 0 ? AgesStatus.Ok : r.performance == 1 ? AgesStatus.Warn : AgesStatus.Error,
                         "Performance " + names[Mathf.Clamp(r.performance, 0, 3)]);
                blocking.Set(world.IsBlocking ? AgesStatus.Warn : AgesStatus.Off, world.IsBlocking ? "Blocking" : "Not blocking");
                stats.Set("Cells activated / loaded", $"{r.cells_activated} / {r.cells_loaded}");
                stats.Set("Loads in flight", r.loads_in_flight.ToString());
            };
            refresh();
            body.schedule.Execute(refresh).Every(250);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var world = (StreamingWorld)target;
            if (world.layout == null)
                yield return AgesIssue.Warning("Pick the layout that the Scene Splitter wrote.", world).At("layout")
                    .WithFix("Open Scene Splitter", () => SceneSplitterWindow.Open());
            else if (!world.layout.IsCooked)
                yield return AgesIssue.Error("The layout has no cooked data: open Window > AGES > Streaming > Scene Splitter and split the scene again.", world).At("layout");
        }
    }

    [CustomEditor(typeof(StreamingSource)), CanEditMultipleObjects]
    internal sealed class StreamingSourceEditor : AgesInspector
    {
        static StreamingLayout Layout => CellViewState.CurrentLayout(out _);

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("targetState", "Target state"));
            body.Add(Field("priority"));
            body.Add(Field("blockOnSlow", "Block on slow loading"));
            body.Add(Field("velocitySorting", "Velocity sorting"));
            body.Add(Field("ignoreHeight", "Ignore height"));
            var grids = new AgesSection("Grids", "stream.source.grids", false);
            grids.Add(GridList("includeGrids", "Only these grids"));
            grids.Add(GridList("excludeGrids", "Skip these grids"));
            body.Add(grids);
            var shapes = new AgesSection("Shapes", "stream.source.shapes");
            shapes.Add(Field("shapes"));
            shapes.Add(Field("extraRadius", "Extra radius (m)"));
            body.Add(shapes);
        }

        VisualElement GridList(string property, string label)
        {
            var box = new VisualElement();
            box.Add(Field(property, label));
            var layout = Layout;
            if (layout != null && targets.Length == 1)
            {
                var names = layout.grids.Select(g => g.name).ToList();
                var add = new Button { text = "Add grid ▾" };
                add.clicked += () =>
                {
                    var menu = new GenericDropdownMenu();
                    foreach (string n in names)
                        menu.AddItem(n, false, () =>
                        {
                            serializedObject.Update();
                            var list = serializedObject.FindProperty(property);
                            list.arraySize++;
                            list.GetArrayElementAtIndex(list.arraySize - 1).stringValue = n;
                            serializedObject.ApplyModifiedProperties();
                        });
                    menu.DropDown(add.worldBound, add, DropdownMenuSizeMode.Content);
                };
                box.Add(add);
            }
            return box;
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var source = (StreamingSource)target;
            var layout = Layout;
            if (layout == null) yield break;
            var names = new HashSet<string>(layout.grids.Select(g => g.name));
            foreach (var list in new[] { source.includeGrids, source.excludeGrids })
                foreach (string name in list.Where(n => !names.Contains(n)).Distinct().ToList())
                    yield return AgesIssue.Error($"The layout has no grid '{name}'.", source)
                        .WithFix("Remove", () => AgesUndo.Modify(source, "Remove Grid Name", () => list.RemoveAll(n => n == name)));
        }

        // Radius handles for the shapes with their own radius.
        void OnSceneGUI()
        {
            var source = (StreamingSource)target;
            var t = source.transform;
            for (int i = 0; i < source.shapes.Count; i++)
            {
                var s = source.shapes[i];
                if (s.useGridRange) continue;
                var centre = t.position + t.rotation * s.offset;
                var forward = t.rotation * Quaternion.Euler(s.rotation) * Vector3.forward;
                Handles.color = CellColors.Ok;
                EditorGUI.BeginChangeCheck();
                var at = Handles.Slider(centre + forward * s.radius, forward,
                                        HandleUtility.GetHandleSize(centre + forward * s.radius) * 0.06f, Handles.DotHandleCap, 0);
                if (!EditorGUI.EndChangeCheck()) continue;
                Undo.RecordObject(source, "Change Source Radius");
                s.radius = Mathf.Max(0, Vector3.Dot(at - centre, forward));
                AgesUndo.Changed(source);
            }
        }
    }
}
