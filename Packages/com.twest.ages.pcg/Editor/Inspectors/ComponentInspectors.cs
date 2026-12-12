// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.Splines;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Pcg.Editor
{
    [CustomEditor(typeof(ProceduralWorld))]
    internal sealed class ProceduralWorldEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new NativeLibraryStatus("pcg", PcgEditorMenus.Package));
            AddFields(body);
            var statistics = new AgesSection("Statistics", "pcg-world-statistics");
            var stats = new StatsPanel();
            statistics.Add(stats);
            body.Add(statistics);
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(PcgEditorMenus.RegenerateAll) { text = "Regenerate All" });
            buttons.Add(new Button(() => ((ProceduralWorld)target).ResetWorld())
            { text = "Reset World", tooltip = "Drop all output and caches, then generate again" });
            body.Add(buttons);

            void Update()
            {
                if (target == null) return;
                var s = ((ProceduralWorld)target).Stats;
                stats.Set("Generators", GraphDebug.Generators(null).Count().ToString());
                stats.Set("Waves", s.waves.ToString("N0"));
                stats.Set("Tasks", $"{s.tasksRun:N0} run, {s.tasksCached:N0} cached, {s.tasksCulled:N0} culled");
                stats.Set("Cells", $"{s.cellsCompleted:N0} completed, {s.cellsCleaned:N0} cleaned");
                stats.Set("Points", s.points.ToString("N0"));
                stats.Set("Time", Inspection.Number(s.milliseconds) + " ms");
            }

            Update();
            body.schedule.Execute(Update).Every(500);
        }
    }

    /// <summary>Every kind of source: its fields, what is wrong with them, and a resend button.</summary>
    [CustomEditor(typeof(ProceduralSource), true), CanEditMultipleObjects]
    internal sealed class ProceduralSourceEditor : AgesInspector
    {
        readonly BoxBoundsHandle _box = new BoxBoundsHandle();

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var hint = new Label("Graphs find this object with Get Sources, by kind and by the tags of a Source Tags component.");
            hint.AddToClassList("ages-muted");
            hint.style.whiteSpace = WhiteSpace.Normal;
            body.Add(hint);
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(() => { foreach (ProceduralSource s in targets) s.MarkDirty(); })
            { text = "Send Again", tooltip = "Send this source's data to the generators again" });
            if (target is Component c && c.GetComponent<ProceduralSourceTags>() == null)
                buttons.Add(new Button(() => Undo.AddComponent<ProceduralSourceTags>(c.gameObject)) { text = "Add Tags" });
            body.Add(buttons);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            switch (target)
            {
                case VolumeSource v when v.size.x == 0 || v.size.y == 0 || v.size.z == 0:
                    yield return AgesIssue.Error("Size has a zero component, so the volume is empty.", v)
                        .WithFix("Use 10 m", () => AgesUndo.Modify(v, "Set size", () => v.size = new Vector3(10, 10, 10)));
                    break;
                case SplineSource s:
                    var splines = s.GetComponent<SplineContainer>();
                    if (splines == null || s.splineIndex >= splines.Splines.Count)
                        yield return AgesIssue.Error("There is no spline with this index.", s)
                            .WithFix("Use the first", () => AgesUndo.Modify(s, "Set spline", () => s.splineIndex = 0));
                    else if (splines.Splines[s.splineIndex].Count < 2)
                        yield return AgesIssue.Warning("The spline needs at least two knots: add knots in the Spline component.", s);
                    break;
                case TerrainSource t:
                    var terrain = t.terrain != null ? t.terrain : t.GetComponent<Terrain>();
                    if (terrain == null || terrain.terrainData == null)
                    {
                        var issue = AgesIssue.Error("No terrain: assign one, or add this component to a Terrain.", t);
                        var found = Object.FindAnyObjectByType<Terrain>();
                        if (found != null) issue.WithFix($"Use {found.name}", () => AgesUndo.Modify(t, "Set terrain", () => t.terrain = found));
                        yield return issue;
                    }
                    break;
                case MeshSource m:
                    var filter = m.meshFilter != null ? m.meshFilter : m.GetComponent<MeshFilter>();
                    var mesh = filter != null ? filter.sharedMesh : null;
                    if (mesh == null)
                        yield return AgesIssue.Error("No mesh: add a Mesh Filter with a mesh to this object, or assign a mesh to the one it has.", m);
                    else if (!mesh.isReadable && AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(mesh)) is ModelImporter importer)
                        yield return AgesIssue.Warning("Players cannot read this mesh; turn on Read/Write.", mesh)
                            .WithFix("Enable Read/Write", () =>
                            {
                                importer.isReadable = true;
                                importer.SaveAndReimport();
                            });
                    break;
                case PointSetSource p when p.pointSet == null && (!p.childTransforms || p.transform.childCount == 0):
                    yield return AgesIssue.Warning("No points: assign a Point Set, or enable child transforms and add children.", p);
                    break;
                case ParameterSetSource set:
                    var twice = set.entries.GroupBy(e => e.name).Where(g => g.Count() > 1 && !string.IsNullOrEmpty(g.Key))
                                   .Select(g => g.Key).ToList();
                    if (twice.Count > 0)
                        yield return AgesIssue.Warning($"Names used twice: {string.Join(", ", twice)}.", set);
                    if (set.entries.Any(e => string.IsNullOrEmpty(e.name)))
                        yield return AgesIssue.Error("Every entry needs a name: type one in each entry, or remove the empty ones.", set)
                            .WithFix("Remove unnamed entries", () => AgesUndo.Modify(set, "Remove unnamed entries", () => set.entries = set.entries.Where(e => !string.IsNullOrEmpty(e.name)).ToArray()));
                    break;
            }
        }

        void OnSceneGUI()
        {
            if (target is not VolumeSource v) return;
            SizeHandle.Draw(v, v.size, _box, (size, center) =>
            {
                Undo.RecordObjects(new Object[] { v, v.transform }, "Resize volume");
                v.size = size;
                v.transform.position = v.transform.TransformPoint(center);
                v.MarkDirty();
            });
        }
    }

    [CustomEditor(typeof(GenerationSource)), CanEditMultipleObjects]
    internal sealed class GenerationSourceEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var hint = new Label("Generators with runtime generation create cells around this object.");
            hint.AddToClassList("ages-muted");
            hint.style.whiteSpace = WhiteSpace.Normal;
            body.Add(hint);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (!GraphDebug.Generators(null).Any(g => g.runtimeGeneration))
                yield return AgesIssue.Info("No generator in the scene has runtime generation on, so this has no effect.", target);
        }
    }

    [CustomEditor(typeof(ProceduralSourceTags)), CanEditMultipleObjects]
    internal sealed class ProceduralSourceTagsEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var tags = (ProceduralSourceTags)target;
            if (tags.GetComponent<ProceduralSource>() == null)
                yield return AgesIssue.Warning("There is no source component on this object, so the tags are not used: add a source (for example Mesh Source) to this object.", tags);
        }
    }

    [CustomEditor(typeof(ProceduralPointSet))]
    internal sealed class ProceduralPointSetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var set = (ProceduralPointSet)target;
            var count = new Label();
            body.Add(count);
            var points = Field("points");
            body.Add(points);
            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.Add(new Button(() => AddSelected(set))
            { text = "Add Selected Transforms", tooltip = "Add one point per selected scene object (lock this Inspector first)" });
            buttons.Add(new Button(() => AgesUndo.Modify(set, "Clear points", () => { set.points.Clear(); set.MarkDirty(); }))
            { text = "Clear" });
            body.Add(buttons);
            points.RegisterValueChangeCallback(_ => set.MarkDirty());
            void Count() { if (set != null) count.text = $"{set.points.Count:N0} points"; }
            Count();
            body.schedule.Execute(Count).Every(500);
        }

        internal static void AddSelected(ProceduralPointSet set)
        {
            var transforms = Selection.GetTransforms(SelectionMode.Unfiltered | SelectionMode.ExcludePrefab);
            AgesUndo.Modify(set, "Add points", () =>
            {
                foreach (var t in transforms.OrderBy(t => t.GetSiblingIndex()))
                {
                    var p = ProceduralPointSet.Point.Default;
                    p.position = t.position;
                    p.rotation = t.eulerAngles;
                    p.scale = t.lossyScale;
                    set.points.Add(p);
                }
                set.MarkDirty();
            });
        }
    }
}
