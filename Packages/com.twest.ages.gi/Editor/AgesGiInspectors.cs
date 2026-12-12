// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Gi.Editor
{
    [CustomEditor(typeof(AgesGIRendererFeature))]
    public sealed class AgesGIRendererFeatureEditor : AgesInspector
    {
    }

    [CustomEditor(typeof(AgesGICardSet)), CanEditMultipleObjects]
    public sealed class AgesGICardSetEditor : AgesInspector
    {
        Label _count;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            _count = new Label();
            _count.AddToClassList("ages-muted");
            body.Add(_count);
            body.Add(new Button(() =>
            {
                foreach (var t in targets) Bake((AgesGICardSet)t);
                Revalidate();
            }) { text = "Bake Cards", tooltip = "Rebuild the capture boxes from the mesh" });
        }

        internal static void Bake(AgesGICardSet set)
        {
            AgesUndo.Record(set, "Bake GI Cards");
            if (!set.Bake(out string error)) Debug.LogError($"[ages:gi] {set.name}: {error}", set);
            AgesUndo.Changed(set);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var set = (AgesGICardSet)target;
            if (_count != null) _count.text = $"{set.CardCount} cards";
            if (set.mesh == null)
                yield return AgesIssue.Error("No mesh assigned: drag the mesh these cards are for into Mesh.", set).At("mesh");
            else if (set.IsStale)
                yield return AgesIssue.Warning(set.CardCount == 0 ? "Not baked yet." : "The mesh changed since the cards were baked.", set)
                    .WithFix("Bake", () => Bake(set));
        }
    }

    [CustomEditor(typeof(AgesGIObject)), CanEditMultipleObjects]
    public sealed class AgesGIObjectEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var obj = (AgesGIObject)target;
            if (obj.Mesh == null)
                yield return AgesIssue.Error("The MeshFilter has no mesh: assign one, or remove this component.", obj);
            else if (obj.cardSet != null && obj.cardSet.mesh != obj.Mesh)
                yield return AgesIssue.Warning("The card set was baked from a different mesh: bake it again for this mesh, or assign the matching card set.", obj).At("cardSet");
            else if (obj.cardSet == null && !obj.Mesh.isReadable)
                yield return AgesIssue.Warning("The mesh is not readable: players cannot build its cards. Create a card set.", obj)
                    .WithFix("Create Card Set", () => AgesGiMenus.CreateCardSet(obj));
            else if (obj.cardSet == null)
                yield return AgesIssue.Info("Cards are built when the scene loads. A card set saves that time.", obj)
                    .WithFix("Create Card Set", () => AgesGiMenus.CreateCardSet(obj));
        }
    }

    [CustomEditor(typeof(AgesGIOptOut)), CanEditMultipleObjects]
    public sealed class AgesGIOptOutEditor : AgesInspector
    {
    }

    [CustomEditor(typeof(AgesGIQuality))]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesGIQualityEditor : AgesInspector
    {
        // Budgets only; shading settings stay as they are.
        static readonly string[] PresetFields =
        {
            "atlasSize", "maxCards", "cardMaxResolution", "captureTexelsPerFrame",
            "directTexelsPerFrame", "indirectTexelsPerFrame", "maxProbes", "probeTracesPerFrame",
        };
        static readonly (string Name, int[] Values)[] Presets =
        {
            ("Performance", new[] { 2048, 4096, 256, 256 * 256, 512 * 512, 256 * 256, 2048, 128 }),
            ("Balanced", new[] { 4096, 8192, 512, 512 * 512, 1024 * 1024, 512 * 512, 4096, 256 }),
            ("High", new[] { 4096, 16384, 512, 1024 * 1024, 2048 * 2048, 1024 * 1024, 8192, 512 }),
        };

        protected override void BuildBody(VisualElement body)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            foreach (var (name, values) in Presets)
                row.Add(new Button(() => ApplyPreset(values)) { text = name, tooltip = "Set the memory and per-frame budgets" });
            body.Add(row);
            AddFields(body);
        }

        void ApplyPreset(int[] values)
        {
            serializedObject.Update();
            for (int i = 0; i < PresetFields.Length; i++)
                serializedObject.FindProperty(PresetFields[i]).intValue = values[i];
            serializedObject.ApplyModifiedProperties();
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var q = (AgesGIQuality)target;
            if (q.atlasSize % 128 != 0)
                yield return AgesIssue.Warning("The atlas edge is rounded down to a multiple of 128.", q)
                    .At("atlasSize").WithFix("Round Down", () => Set(q, "atlasSize", q.atlasSize / 128 * 128));
            if (q.cardMaxResolution < q.cardMinResolution)
                yield return AgesIssue.Warning("The maximum card resolution is below the minimum.", q)
                    .At("cardMaxResolution").WithFix("Use Minimum", () => Set(q, "cardMaxResolution", q.cardMinResolution));
        }

        // Applied through a SerializedObject: it records undo and runs OnValidate, so views re-read the asset.
        static void Set(AgesGIQuality quality, string field, int value)
        {
            var so = new SerializedObject(quality);
            so.FindProperty(field).intValue = value;
            so.ApplyModifiedProperties();
        }
    }

    [CustomEditor(typeof(AgesGIWorld))]
    public sealed class AgesGIWorldEditor : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var debugger = new Button(AgesGiDebuggerWindow.Open) { text = "Debugger" };
            header.Add(debugger);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => AgesGiChecks.Scene((AgesGIWorld)target);
    }
}
