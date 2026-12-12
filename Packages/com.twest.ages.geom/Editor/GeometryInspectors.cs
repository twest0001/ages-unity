// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Geometry.EditorTools
{
    internal static class InspectorUi
    {
        public static VisualElement Row(params VisualElement[] items)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            foreach (var item in items)
            {
                item.style.flexGrow = 1;
                row.Add(item);
            }
            return row;
        }

        public static AgesIssue ReadableIssue(Mesh mesh)
        {
            if (mesh == null || mesh.isReadable) return null;
            string path = AssetDatabase.GetAssetPath(mesh);
            var issue = AgesIssue.Warning($"'{mesh.name}' is not Read/Write enabled: a player build can't edit it.", mesh);
            if (AssetImporter.GetAtPath(path) is ModelImporter importer)
                issue.WithFix("Enable Read/Write", () =>
                {
                    importer.isReadable = true;
                    importer.SaveAndReimport();
                });
            return issue;
        }
    }

    [CustomEditor(typeof(AgesMeshSource))]
    [CanEditMultipleObjects]
    public sealed class AgesMeshSourceInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var source = (AgesMeshSource)target;
            var report = new Button(() => MeshReportWindow.Open().SetTarget(source.gameObject)) { text = "Mesh Report" };
            var tools = new Button(() => GeometryToolsWindow.Open().SetTarget(source.gameObject)) { text = "Geometry Tools" };
            body.Add(InspectorUi.Row(report, tools));
            if (!Application.isPlaying) return;
            var reimport = new Button(() =>
            {
                source.Reimport();
                source.Apply();
            }) { text = "Reset to source", tooltip = "Throw away the edits made while playing" };
            body.Add(reimport);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var source = (AgesMeshSource)target;
            var mesh = source.SourceMesh;
            if (mesh == null && source.TryGetComponent<MeshFilter>(out var filter)) mesh = filter.sharedMesh;
            if (mesh == null)
            {
                yield return AgesIssue.Error("There is no mesh: set Source, or assign a mesh to the MeshFilter on this object.", source);
                yield break;
            }
            var readable = InspectorUi.ReadableIssue(mesh);
            if (readable != null) yield return readable;
            if (source.UpdateCollider && source.TryGetComponent<MeshCollider>(out var collider) && !collider.convex &&
                source.TryGetComponent<Rigidbody>(out var body) && !body.isKinematic)
                yield return AgesIssue.Error("A moving Rigidbody needs a convex MeshCollider.", collider)
                    .WithFix("Make convex", () => AgesUndo.Modify(collider, "Make Collider Convex", () => collider.convex = true));
        }
    }

    [CustomEditor(typeof(AgesSlicer))]
    [CanEditMultipleObjects]
    public sealed class AgesSlicerInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var slicer = (AgesSlicer)target;
            var slice = new Button(() =>
            {
                var center = slicer.GetComponent<Renderer>().bounds.center;
                slicer.Slice(new Plane(Random.onUnitSphere, center));
            }) { text = "Slice through center", tooltip = "A random plane (play mode)" };
            slice.SetEnabled(Application.isPlaying);
            body.Add(slice);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var slicer = (AgesSlicer)target;
            if (slicer.CapMaterial == null)
                yield return AgesIssue.Info("No cap material: cut faces take a neighbouring material.", slicer);
            if (!slicer.TryGetComponent<MeshFilter>(out var filter) || filter.sharedMesh == null) yield break;
            var readable = InspectorUi.ReadableIssue(filter.sharedMesh);
            if (readable != null) yield return readable;
        }
    }

    [CustomEditor(typeof(AgesBooleanBrush))]
    [CanEditMultipleObjects]
    public sealed class AgesBooleanBrushInspector : AgesInspector
    {
        Label _result;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var play = new Button(() => ((AgesBooleanBrush)target).Apply())
            {
                text = "Apply", tooltip = "Run the boolean as a job (play mode)",
            };
            play.SetEnabled(Application.isPlaying);
            var bake = new Button(Bake) { text = "Bake into target", tooltip = "Edit the target's mesh now, with Undo" };
            bake.SetEnabled(!Application.isPlaying);
            body.Add(InspectorUi.Row(play, bake));
            _result = new Label();
            _result.AddToClassList("ages-muted");
            _result.style.whiteSpace = WhiteSpace.Normal;
            body.Add(_result);
        }

        void Bake()
        {
            var brush = (AgesBooleanBrush)target;
            if (brush.target == null) return;
            _result.text = Bake(brush).ToString();
        }

        /// <summary>The target's mesh, edited by the brush and put back with Undo.</summary>
        internal static GeometryReport Bake(AgesBooleanBrush brush)
        {
            var meshTarget = MeshTarget.From(brush.target.gameObject);
            using (var mesh = new AgesMesh(MeshOwner.Editor))
            {
                var report = mesh.SetMesh(meshTarget.Mesh);
                if (report.Succeeded) report = brush.ApplyTo(mesh);
                if (!report.Log(brush).Succeeded) return report;
                var result = new Mesh { name = meshTarget.Mesh.name };
                mesh.ToMesh(result);
                using (AgesUndo.Group("Bake Boolean Brush"))
                {
                    meshTarget.Replace(result, "Bake Boolean Brush", out _);
                    var serialized = new SerializedObject(brush.target);
                    serialized.FindProperty("source").objectReferenceValue = result;
                    serialized.ApplyModifiedProperties();
                }
                return report;
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var brush = (AgesBooleanBrush)target;
            if (brush.target == null)
            {
                var parent = brush.GetComponentInParent<AgesMeshSource>();
                var issue = AgesIssue.Error("Set Target: the mesh this brush edits.", brush).At("target");
                if (parent != null)
                    issue.WithFix("Use parent", () => AgesUndo.Modify(brush, "Set Brush Target", () => brush.target = parent));
                yield return issue;
            }
            if (brush.size.x <= 0 || (brush.shape == BrushShape.Box && (brush.size.y <= 0 || brush.size.z <= 0)))
                yield return AgesIssue.Error("Size must be above zero.", brush).At("size")
                .WithFix("Set the size to 1 m", () => AgesUndo.Modify(brush, "Set brush size", () => brush.size = Vector3.one));
            if (brush.applyOnTrigger && !(brush.TryGetComponent<Collider>(out var collider) && collider.isTrigger))
                yield return AgesIssue.Warning("Apply On Trigger needs a trigger Collider on this object.", brush)
                    .WithFix("Add trigger", () =>
                    {
                        var box = Undo.AddComponent<BoxCollider>(brush.gameObject);
                        box.isTrigger = true;
                        box.size = brush.size;
                    });
        }
    }

    [CustomEditor(typeof(GeometryRecipe))]
    [CanEditMultipleObjects]
    public sealed class GeometryRecipeInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new ManagedReferenceList(serializedObject.FindProperty("steps"), typeof(GeometryStep), "Steps"));
            var apply = new Button(() => GeometryMenus.Apply(mesh => ((GeometryRecipe)target).Apply(mesh), target.name))
            {
                text = "Apply to selected meshes",
                tooltip = "Lock this Inspector, select meshes or objects, then press",
            };
            body.Add(apply);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var recipe = (GeometryRecipe)target;
            if (recipe.steps.Count == 0) yield return AgesIssue.Info("Add steps with +. They run from top to bottom.", recipe);
            else if (recipe.steps.Any(s => s == null))
                yield return AgesIssue.Warning("A step's type is missing; it is skipped.", recipe).WithFix("Remove it",
                    () => AgesUndo.Modify(recipe, "Remove Missing Steps", () => recipe.steps.RemoveAll(s => s == null)));
        }
    }

    [CustomEditor(typeof(GeometryImportRules))]
    public sealed class GeometryImportRulesInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var reimport = new Button(() => Reimport((GeometryImportRules)target))
            {
                text = "Reimport matching models",
                tooltip = "Run the rules on models that were imported before them",
            };
            body.Add(reimport);
        }

        internal static int Reimport(GeometryImportRules rules)
        {
            AssetDatabase.SaveAssetIfDirty(rules);
            var paths = AssetDatabase.FindAssets("t:Model").Select(AssetDatabase.GUIDToAssetPath)
                .Where(p => rules.Match(p, GeometryPostprocessor.LabelsOf(p)) != null).ToList();
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (var path in paths) AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate);
            }
            finally
            {
                AssetDatabase.StopAssetEditing();
            }
            Debug.Log($"AGES Geometry: reimported {paths.Count} model(s).", rules);
            return paths.Count;
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var rules = (GeometryImportRules)target;
            var used = GeometryPostprocessor.FindRules(out string path);
            if (used != null && used != rules)
                yield return AgesIssue.Warning($"The importer uses {path}, not this asset: delete or merge this asset, or point the importer at it.", used);
            if (rules.rules.Count == 0) yield return AgesIssue.Info("Add a rule: a folder or label, then a recipe or LODs.", rules);
            foreach (var rule in rules.rules)
            {
                if (rule == null || !rule.enabled) continue;
                if (string.IsNullOrEmpty(rule.folder) && string.IsNullOrEmpty(rule.label))
                    yield return AgesIssue.Warning($"'{rule.name}' matches nothing: give it a folder or a label.", rules);
                else if (!string.IsNullOrEmpty(rule.folder) && !Directory.Exists(rule.folder))
                    yield return AgesIssue.Warning($"'{rule.name}': folder '{rule.folder}' does not exist.", rules);
                if (rule.recipe == null && (rule.lods == null || rule.lods.Count == 0))
                    yield return AgesIssue.Info($"'{rule.name}' has no recipe and no LODs, so it changes nothing.", rules);
            }
        }
    }
}
