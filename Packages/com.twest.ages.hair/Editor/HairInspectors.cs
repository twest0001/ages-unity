// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Hair.Components;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Hair.Editor
{
    using AgesHair = Ages.Hair.Components.AgesHair;

    static class HairEditing
    {
        /// <summary>Cooks, saves the asset and reports failures in the console.</summary>
        public static void Cook(Object asset, Action cook)
        {
            try
            {
                Undo.RecordObject(asset, "Cook Hair");
                cook();
                EditorUtility.SetDirty(asset);
                AssetDatabase.SaveAssetIfDirty(asset);
            }
            catch (Exception e) { Debug.LogError($"[ages:hair] {asset.name}: {e.Message}", asset); }
        }

        public static IEnumerable<AgesIssue> Library(Object context)
        {
            if (!HairSystem.TryOpen())
                yield return AgesIssue.Error("The ages_hair library is not usable: " + HairSystem.Error, context);
        }
    }

    [CustomEditor(typeof(AgesHairGroom))]
    sealed class HairGroomInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var groom = (AgesHairGroom)target;
            header.Add(new Button(() => { HairEditing.Cook(groom, groom.Cook); Revalidate(); }) { text = "Cook" });
        }

        protected override void BuildBody(VisualElement body)
        {
            var groom = (AgesHairGroom)target;
            body.Add(new Label($"{groom.CurveCount} strands, {groom.positions.Length} points, " +
                               $"{(groom.Cooked?.Length ?? 0) / 1024} KiB cooked"));
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var groom = (AgesHairGroom)target;
            foreach (var issue in HairEditing.Library(groom)) yield return issue;
            for (int i = 0; i < groom.CurveCount; i++)
                if (groom.curveOffsets[i + 1] - groom.curveOffsets[i] < 2)
                {
                    yield return AgesIssue.Error($"Strand {i} has fewer than 2 points: re-import the groom, or delete that strand in the source file.", groom);
                    break;
                }
            if (groom.CurveCount == 0)
                yield return AgesIssue.Info("The groom has no strands yet. Import a groom file, or add strands in code.", groom);
            else if (groom.Cooked == null || groom.Cooked.Length == 0)
                yield return AgesIssue.Warning("Not cooked.", groom)
                    .WithFix("Cook", () => HairEditing.Cook(groom, groom.Cook));
        }
    }

    [CustomEditor(typeof(AgesHairBinding))]
    sealed class HairBindingInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var binding = (AgesHairBinding)target;
            header.Add(new Button(() => { HairEditing.Cook(binding, binding.Cook); Revalidate(); }) { text = "Cook" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var binding = (AgesHairBinding)target;
            foreach (var issue in HairEditing.Library(binding)) yield return issue;
            if (binding.groom == null || binding.mesh == null)
                yield return AgesIssue.Error("Assign a groom and a mesh: fill both Groom and Mesh on the binding.", binding);
            else if (binding.Cooked == null || binding.Cooked.Length == 0)
                yield return AgesIssue.Warning("Not cooked: press Cook on the binding.", binding)
                    .WithFix("Cook", () => HairEditing.Cook(binding, binding.Cook));
        }
    }

    [CustomEditor(typeof(AgesHairPhysics))]
    sealed class HairPhysicsInspector : AgesInspector { }

    [CustomEditor(typeof(AgesHair))]
    sealed class HairComponentInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var hair = (AgesHair)target;
            foreach (var issue in HairEditing.Library(hair)) yield return issue;
            if (hair.groom == null)
                yield return AgesIssue.Error("No groom: assign a groom asset to Groom.", hair).At("groom");
            if (hair.binding != null && hair.GetComponent<Renderer>() == null)
                yield return AgesIssue.Error("A bound groom needs the skinned mesh renderer on the same GameObject: move this component onto the mesh object.", hair);
            if (hair.binding != null && hair.binding.groom != hair.groom)
                yield return AgesIssue.Error("The binding was made for another groom.", hair)
                    .WithFix("Clear the binding", () => AgesUndo.Modify(hair, "Clear hair binding", () => hair.binding = null));
            var s = hair.transform.lossyScale;
            if (Mathf.Abs(s.x - s.y) > 1e-4f || Mathf.Abs(s.x - s.z) > 1e-4f || s.x <= 0f)
                yield return AgesIssue.Error("The scale must be uniform and positive.", hair)
                .WithFix("Make the scale uniform", () =>
                {
                    Undo.RecordObject(hair.transform, "Make scale uniform");
                    float u = Mathf.Abs(hair.transform.localScale.x) > 1e-4f ? Mathf.Abs(hair.transform.localScale.x) : 1f;
                    hair.transform.localScale = new Vector3(u, u, u);
                });
            if (hair.physics == null)
                yield return AgesIssue.Info("No physics profile: the library defaults are used.", hair).WithCreateDefault(hair, "physics", "Create physics profile");
        }
    }

    [CustomEditor(typeof(Components.AgesHairCollider))]
    sealed class HairColliderInspector : AgesInspector
    {
        readonly BoxBoundsHandle _box = new BoxBoundsHandle();

        void OnSceneGUI()
        {
            var collider = (Components.AgesHairCollider)target;
            var t = collider.transform;
            using var scope = new Handles.DrawingScope(new Color(0.3f, 0.8f, 1f), t.localToWorldMatrix);
            EditorGUI.BeginChangeCheck();
            var center = collider.center;
            float radius = collider.radius;
            float height = collider.height;
            var half = collider.halfExtents;
            if (collider.shape == Components.AgesHairCollider.Shape.Box)
            {
                _box.center = center;
                _box.size = half * 2f;
                _box.DrawHandle();
                center = _box.center;
                half = _box.size * 0.5f;
            }
            else
            {
                radius = Handles.RadiusHandle(Quaternion.identity, center, radius);
                if (collider.shape == Components.AgesHairCollider.Shape.Capsule)
                {
                    var top = center + Vector3.up * (0.5f * height);
                    var moved = Handles.Slider(top, Vector3.up, HandleUtility.GetHandleSize(top) * 0.08f,
                                               Handles.DotHandleCap, 0f);
                    height = Mathf.Max(0f, 2f * (moved.y - center.y));
                }
            }
            if (!EditorGUI.EndChangeCheck()) return;
            Undo.RecordObject(collider, "Edit Hair Collider");
            collider.center = center;
            collider.radius = radius;
            collider.height = height;
            collider.halfExtents = half;
        }
    }
}
