// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.EditorTools;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Water.Editor
{
    [CustomEditor(typeof(AgesWaterManager))]
    sealed class AgesWaterManagerInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => WaterValidation.Setup(target);

        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => WaterDebuggerWindow.Open()) { text = "Debugger" });
        }
    }

    /// <summary>The URP renderer feature that draws the water.</summary>
    [CustomEditor(typeof(AgesWaterRendererFeature))]
    sealed class AgesWaterRendererFeatureInspector : AgesInspector { }

    [CustomEditor(typeof(AgesWaterSurface))]
    sealed class AgesWaterSurfaceInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            foreach (var issue in WaterValidation.Setup(target)) yield return issue;
            foreach (var issue in WaterValidation.Surface(target)) yield return issue;
        }

        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => WaterDebuggerWindow.Open()) { text = "Debugger" });
        }
    }

    [CustomEditor(typeof(AgesWaterMaterialProfile)), CanEditMultipleObjects]
    sealed class AgesWaterMaterialProfileInspector : AgesInspector { }

    /// <summary>Ocean, lake and river.</summary>
    [CustomEditor(typeof(AgesWaterVolume), true), CanEditMultipleObjects]
    sealed class AgesWaterVolumeInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => ToolManager.SetActiveTool<WaterSplineTool>())
            {
                text = "Edit spline", tooltip = "Points, tangents, width, depth and flow in the Scene view",
            });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => WaterValidation.Volume((AgesWaterVolume)target);
    }

    [CustomEditor(typeof(AgesWaterExclusionBox)), CanEditMultipleObjects]
    sealed class AgesWaterExclusionBoxInspector : AgesInspector { }

    [CustomEditor(typeof(AgesWaterQuery)), CanEditMultipleObjects]
    sealed class AgesWaterQueryInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (Object.FindAnyObjectByType<AgesWaterManager>() == null)
                yield return AgesIssue.Error("There is no Water Manager in the scene.", target)
                    .WithFix("Add one", () => WaterMenus.EnsureManager());
        }
    }

    [CustomEditor(typeof(AgesBuoyancy)), CanEditMultipleObjects]
    sealed class AgesBuoyancyInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => WaterValidation.Floater((AgesBuoyancy)target);

        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() =>
            {
                foreach (var t in targets) WaterValidation.SpreadPontoons((AgesBuoyancy)t);
                serializedObject.Update();
            }) { text = "4 pontoons", tooltip = "Replace the pontoons with four fitted to the Box Collider" });
        }

        void OnSceneGUI()
        {
            var b = (AgesBuoyancy)target;
            if (b.mode != BuoyancyMode.Pontoons || b.pontoons == null) return;

            var t = b.transform;
            var origin = t.position;
            if (b.Settings.centerOnCenterOfMass && b.TryGetComponent<Rigidbody>(out var body))
                origin = Application.isPlaying ? body.worldCenterOfMass : t.position + t.rotation * body.centerOfMass;

            for (int i = 0; i < b.pontoons.Length; ++i)
            {
                var p = b.pontoons[i];
                var world = origin + t.rotation * p.position;

                float under = 0f;
                if (Application.isPlaying && AgesWaterManager.Instance != null &&
                    AgesWaterManager.Instance.TrySample(world - Vector3.up * p.radius, true, out var s))
                    under = Mathf.Clamp(s.immersion, 0f, 2f * p.radius);
                float volume = Mathf.PI * under * under * (3f * p.radius - under) / 3f;

                Handles.color = under > 0f ? new Color(0.2f, 0.6f, 1f) : new Color(1f, 0.8f, 0.2f);
                Handles.DrawWireDisc(world, Vector3.up, p.radius);
                Handles.DrawWireDisc(world, t.right, p.radius);
                Handles.DrawWireDisc(world, t.forward, p.radius);
                if (Application.isPlaying) Handles.Label(world + Vector3.up * p.radius, $"{volume:0.00} m³");

                EditorGUI.BeginChangeCheck();
                var moved = Handles.PositionHandle(world, t.rotation);
                float radius = Handles.ScaleValueHandle(p.radius, world + t.right * p.radius, t.rotation,
                    HandleUtility.GetHandleSize(world) * 0.6f, Handles.CubeHandleCap, 0.01f);
                if (EditorGUI.EndChangeCheck())
                {
                    Undo.RecordObject(b, "Edit pontoon");
                    b.pontoons[i] = new Pontoon
                    {
                        position = Quaternion.Inverse(t.rotation) * (moved - origin), radius = Mathf.Max(radius, 0.001f),
                    };
                    b.MarkDirty();
                    EditorUtility.SetDirty(b);
                }
            }
        }
    }

    [CustomEditor(typeof(AgesBuoyancyPreset)), CanEditMultipleObjects]
    sealed class AgesBuoyancyPresetInspector : AgesInspector { }

    [CustomEditor(typeof(AgesWaterHeightmap))]
    sealed class AgesWaterHeightmapInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var map = (AgesWaterHeightmap)target;
            AddFields(body);
            var terrain = new ObjectField("Bake from") { objectType = typeof(Terrain), allowSceneObjects = true };
            body.Add(terrain);
            body.Add(new Button(() =>
            {
                if (terrain.value is Terrain source)
                {
                    Undo.RegisterCompleteObjectUndo(map, "Bake water heightmap");
                    map.Bake(source, Mathf.Max(map.spacing, 0.1f));
                    EditorUtility.SetDirty(map);
                    serializedObject.Update();
                    Revalidate();
                }
            }) { text = "Bake" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (!((AgesWaterHeightmap)target).IsValid)
                yield return AgesIssue.Warning("Nothing is baked yet: choose a terrain and press Bake.", target);
        }
    }

    [CustomEditor(typeof(AgesWaterWavesAsset)), CanEditMultipleObjects]
    sealed class AgesWaterWavesInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => WaveEditorWindow.Show((AgesWaterWavesAsset)target)) { text = "Wave Editor" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => WaterValidation.Waves((AgesWaterWavesAsset)target);
    }
}
