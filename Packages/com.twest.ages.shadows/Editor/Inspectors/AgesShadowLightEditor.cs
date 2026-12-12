// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Shadows.Editor
{
    [CustomEditor(typeof(AgesShadowLight))]
    [CanEditMultipleObjects]
    public sealed class AgesShadowLightEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("resolutionBias", "Resolution bias"));
            var ends = new VisualElement();
            ends.AddToClassList("ages-row");
            var sharper = new Label("← sharper (more pages)");
            sharper.AddToClassList("ages-muted");
            sharper.AddToClassList("ages-grow");
            var softer = new Label("softer →");
            softer.AddToClassList("ages-muted");
            ends.Add(sharper);
            ends.Add(softer);
            body.Add(ends);
            bool local = targets.Cast<AgesShadowLight>().All(l => l.IsLocal);
            if (local) body.Add(Field("sourceRadius", "Source radius (m)"));
            else body.Add(Field("sunAngle", "Sun angle (°)"));
            body.Add(Field("ditherScale", "Dither scale"));
            body.Add(Field("neverCache", "Never cache"));
            var invalidate = new Button(() =>
            {
                foreach (var l in targets.Cast<AgesShadowLight>()) l.Invalidate();
                SceneView.RepaintAll();
            }) { text = "Invalidate cached pages", tooltip = "Render this light's pages again on the next frame." };
            body.Add(invalidate);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var l = (AgesShadowLight)target;
            var light = l.Light;
            if (light.type != LightType.Directional && !l.IsLocal)
                yield return AgesIssue.Info("Virtual shadow maps cover directional, spot and point lights; this light keeps URP shadows.", l);
            else if (light.shadows == LightShadows.None)
                yield return AgesIssue.Warning("Shadows are off on this light.", light)
                    .WithFix("Turn on soft shadows", () => AgesUndo.Modify(light, "Enable Shadows", () => light.shadows = LightShadows.Soft));
            else if (l.IsLocal)
                yield return AgesIssue.Info("URP Lit keeps URP's shadows for this light. Shaders and Shader Graphs read the virtual one with " +
                                            "AgesShadowsLocal (up to four spot and point lights per camera).", l);
            else if (AgesShadowsSetup.MainDirectionalLight() != light)
                yield return AgesIssue.Info("This isn't the main light (Lighting > Sun Source, or the brightest), so it keeps URP shadows.", l);
            var data = AgesShadowsSetup.ActiveRenderer();
            if (data != null && AgesShadowsSetup.FindFeature(data) == null)
                yield return AgesIssue.Warning($"The active renderer '{data.name}' has no AGES Virtual Shadow Maps feature.", data)
                    .WithFix("Add to active renderer", () => AgesShadowsSetup.AddFeature(data));
        }
    }

    [CustomEditor(typeof(AgesShadowCaster))]
    [CanEditMultipleObjects]
    public sealed class AgesShadowCasterEditor : AgesInspector
    {
        Label _help;

        static string Explain(AgesVsmInvalidation mode) => mode switch
        {
            AgesVsmInvalidation.Auto => "Pages are drawn again when the renderer moves or changes.",
            AgesVsmInvalidation.Always => "Pages are drawn again every frame (vertex animation, cloth).",
            AgesVsmInvalidation.Rigid => "Pages are drawn again only when it moves, never for material animation.",
            _ => "Never drawn again, even if it moves: it is treated as part of the static world.",
        };

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("invalidation", "Invalidation"));
            _help = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            _help.AddToClassList("ages-muted");
            body.Add(_help);
            body.Add(Field("oftenMoving", "Often moving"));
            var prop = serializedObject.FindProperty("invalidation");
            _help.text = Explain((AgesVsmInvalidation)prop.intValue);
            body.schedule.Execute(() =>
            {
                if (prop.serializedObject.targetObject != null)
                    _help.text = prop.hasMultipleDifferentValues ? "—" : Explain((AgesVsmInvalidation)prop.intValue);
            }).Every(200);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (AgesShadowCaster)target;
            if (c.GetComponent<Renderer>() == null)
                yield return AgesIssue.Warning("Shadow Caster overrides need a renderer on the same object: add a Mesh Renderer, or move this component onto the mesh object.", c);
        }
    }

    // Renderer features are drawn with IMGUI inside the renderer asset's
    // inspector, so this one has both paths.
    [CustomEditor(typeof(AgesShadowsRendererFeature))]
    public sealed class AgesShadowsRendererFeatureEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("settings"));
            var inline = new VisualElement();
            body.Add(inline);
            var prop = serializedObject.FindProperty("settings");
            void Rebuild()
            {
                inline.Clear();
                if (prop.objectReferenceValue != null) inline.Add(new UnityEditor.UIElements.InspectorElement(prop.objectReferenceValue));
            }
            Rebuild();
            UnityEditor.UIElements.BindingExtensions.TrackPropertyValue(inline, prop, _ => Rebuild());
        }

        public override void OnInspectorGUI()
        {
            serializedObject.Update();
            var prop = serializedObject.FindProperty("settings");
            EditorGUILayout.PropertyField(prop);
            if (prop.objectReferenceValue == null && GUILayout.Button("Create settings asset"))
            {
                var s = CreateInstance<AgesShadowSettings>();
                AssetDatabase.CreateAsset(s, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Shadows"), "AgesShadowSettings"));
                prop.objectReferenceValue = s;
            }
            else if (prop.objectReferenceValue != null && GUILayout.Button("Edit settings"))
                Selection.activeObject = prop.objectReferenceValue;
            serializedObject.ApplyModifiedProperties();
            var world = AgesShadowWorld.Active;
            if (world == null) return;
            var stats = world.Stats();
            long total = world.Driver.LastResources.max_physical_pages;
            if (total > 0 && stats.last_feedback_frame > 0)
                EditorGUILayout.LabelField("Page pool", $"{total - System.Math.Max(0, stats.last_free_physical_pages):N0} / {total:N0} pages");
            EditorGUILayout.LabelField("Last frame", $"{world.Driver.LastInfo.raster_view_count} views to render");
        }
    }
}
