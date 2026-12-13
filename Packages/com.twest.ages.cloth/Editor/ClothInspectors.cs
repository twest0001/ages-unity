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

namespace Ages.Cloth.EditorTools
{
    [CustomEditor(typeof(AgesCloth))]
    [CanEditMultipleObjects]
    sealed class AgesClothInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => Each(c => c.Reset())) { text = "Reset", tooltip = "Restart from the animation pose (play mode or preview)" });
            header.Add(new Button(() => Each(c => c.Teleport())) { text = "Teleport", tooltip = "Move without inertia on the next step" });
            header.Add(new Button(() => Each(c =>
            {
                Undo.RecordObject(c, "Apply UE 5.9 teleport defaults");
                ClothPresets.Apply(c, ClothPreset.Ue59SkeletalMesh);
                EditorUtility.SetDirty(c);
            })) { text = "UE 5.9 Teleport Defaults", tooltip = "Teleport at 3 m, no rotation test, reset after a teleport" });
        }

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var tools = new VisualElement();
            tools.AddToClassList("ages-row");
            tools.Add(new Button(() => CreateClothAssetWindow.Open((target as AgesCloth)?.Renderer)) { text = "Create asset…" });
            tools.Add(new Button(() => ClothWeightPainter.Open(target as AgesCloth)) { text = "Paint weights…" });
            tools.Add(new Button(() => ClothPreviewWindow.Open()) { text = "Preview…" });
            tools.Add(new Button(() => ClothDebuggerWindow.Open()) { text = "Debugger…" });
            body.Add(tools);
        }

        void Each(Action<AgesCloth> action)
        {
            foreach (var t in targets.OfType<AgesCloth>()) action(t);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesClothValidator.Check((AgesCloth)target);
    }

    [CustomEditor(typeof(AgesClothAsset))]
    sealed class AgesClothAssetInspector : AgesInspector
    {
        CookStatusView _cook;

        protected override void BuildBody(VisualElement body)
        {
            var asset = (AgesClothAsset)target;
            _cook = new CookStatusView(() =>
            {
                AgesClothValidator.CookAndSave(asset);
                RefreshCook();
                Revalidate();
            });
            body.Add(_cook);
            var sizes = string.Join(", ", asset.lods.Select(l => $"{l.VertexCount} particles / {l.TriangleCount} triangles"));
            body.Add(new Label($"Sim: {sizes}. Render: {asset.render.VertexCount} vertices."));
            // The mesh arrays are too large to show as fields.
            AddFields(body, "lods", "render", "bindPoses", "boneNames");
            RefreshCook();
        }

        void RefreshCook()
        {
            var asset = (AgesClothAsset)target;
            _cook.Set(asset.CookedBytes, asset.Cooked.Length > 0 ? ClothSystem.HashBytes(asset.Cooked) : 0, asset.CookedUtc,
                asset.IsStale, asset.CookError);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesClothValidator.Check((AgesClothAsset)target);
    }

    [CustomEditor(typeof(AgesClothSettings))]
    [CanEditMultipleObjects]
    sealed class AgesClothSettingsInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var preset = new EnumField(ClothPreset.Default) { tooltip = "Preset to apply" };
            header.Add(preset);
            header.Add(new Button(() =>
            {
                foreach (var s in targets.OfType<AgesClothSettings>())
                {
                    Undo.RecordObject(s, "Apply cloth preset");
                    ClothPresets.Apply(s, (ClothPreset)preset.value);
                    EditorUtility.SetDirty(s);
                }
                serializedObject.Update();
            }) { text = "Apply preset" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesClothValidator.Check((AgesClothSettings)target);
    }

    [CustomEditor(typeof(AgesClothShape))]
    [CanEditMultipleObjects]
    sealed class AgesClothShapeInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header) =>
            header.Add(new Button(() =>
            {
                foreach (var s in targets.OfType<AgesClothShape>())
                {
                    Undo.RecordObject(s, "Copy collider into cloth shape");
                    var collider = s.GetComponent<Collider>();
                    if (collider) s.CopyFrom(collider);
                    EditorUtility.SetDirty(s);
                }
                serializedObject.Update();
            }) { text = "Copy collider", tooltip = "Take type and size from the PhysX collider on this object" });

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesClothValidator.Check((AgesClothShape)target);

        void OnSceneGUI() => ClothShapeTools.Handles((AgesClothShape)target);
    }

    [CustomEditor(typeof(AgesClothWind))]
    [CanEditMultipleObjects]
    sealed class AgesClothWindInspector : AgesInspector
    {
    }

    [CustomEditor(typeof(AgesClothWorld))]
    sealed class AgesClothWorldInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                var world = (AgesClothWorld)target;
                if (!world || !Application.isPlaying) return;
                var s = world.Scheduler;
                stats.Set("Cloths", s.ClothCount.ToString());
                stats.Set("Render vertices", s.VertexCount.ToString());
                stats.Set("Main thread", $"{s.TickMilliseconds + s.FinishMilliseconds:0.00} ms");
            }).Every(250);
        }
    }
    [CustomEditor(typeof(AgesClothAnchor))]
    [CanEditMultipleObjects]
    sealed class AgesClothAnchorInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                var pin = target as AgesClothAnchor;
                stats.style.display = pin && Application.isPlaying ? DisplayStyle.Flex : DisplayStyle.None;
                if (!pin || !Application.isPlaying) return;
                var s = pin.State;
                stats.Set("Status", pin.PinId < 0 ? "Waiting for the cloth" : ObjectNames.NicifyVariableName(s.status.ToString()));
                stats.Set("Particle", pin.BoundCloth ? pin.BoundCloth.PinParticle(pin.PinId).ToString() : "-");
                stats.Set("Force", $"{s.force.magnitude:0.0} N (peak {s.peakForce:0.0} N)");
            }).Every(250);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesClothValidator.Check((AgesClothAnchor)target);

        protected override void BuildHeader(VisualElement header) =>
            header.Add(new Button(() =>
            {
                foreach (var p in targets.OfType<AgesClothAnchor>()) p.Rearm();
            }) { text = "Re-arm", tooltip = "Hold again after the pin broke (play mode)" });
    }
}
