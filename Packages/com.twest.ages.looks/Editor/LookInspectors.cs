// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky;
using Ages.Sky.Components;
using Ages.Storm;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;
using SkyLightComponent = Ages.Sky.Components.AgesSkyLight;

namespace Ages.Looks.Editor
{
    [CustomEditor(typeof(LookPreset))]
    [CanEditMultipleObjects]
    public sealed class LookPresetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() =>
            {
                var b = LookEditorKit.FindBlender();
                if (b != null && target is LookPreset p) LookPreview.Look(b, p.values);
            }) { text = "Preview in scene", tooltip = "Shows this look in the open scene. Stop preview puts everything back." });
            row.Add(new Button(LookPreview.StopAll) { text = "Stop preview" });
            body.Add(row);
            AddFields(body);
        }
    }

    [CustomEditor(typeof(LookSet))]
    [CanEditMultipleObjects]
    public sealed class LookSetEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var set = (LookSet)target;
            var missing = global::System.Enum.GetValues(typeof(StormPhaseKind)).Cast<StormPhaseKind>().Where(k => set.Get(k) == null).ToList();
            if (missing.Count > 0)
                yield return AgesIssue.Warning($"No look for: {string.Join(", ", missing.Select(k => ObjectNames.NicifyVariableName(k.ToString())))}. Those phases keep the scene as authored.", set)
                    .WithFix("Add the default looks", () => LookEditorKit.FillMissing(set));
        }
    }

    [CustomEditor(typeof(LookBlender))]
    [CanEditMultipleObjects]
    public sealed class LookBlenderEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() => StormLooksWindow.Open()) { text = "Open Storm Looks" });
            row.Add(new Button(LookPreview.StopAll) { text = "Stop preview", tooltip = "Puts the sun, sky, fog and post-processing back as authored." });
            body.Add(row);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (LookBlender)target;
            if (b.looks == null)
                yield return AgesIssue.Error("No look set: nothing to blend.", b).WithFix("Create the default looks", () =>
                { Undo.RecordObject(b, "Create looks"); b.looks = LookEditorKit.CreateDefaultSet(); EditorUtility.SetDirty(b); });
            if (b.director == null && StormDirectorFinder.None())
                yield return AgesIssue.Warning("There is no Storm Director in the scene, so looks never change with the storm.", b)
                    .WithFix("Add a Thunderstorm", () => Ages.Storm.Editor.StormEditorKit.AddStorm(StormType.Thunderstorm));
            if (b.driveSky && SkyRegistry<SkyLightComponent>.First == null && Object.FindAnyObjectByType<SkyLightComponent>() == null)
                yield return AgesIssue.Info("No AGES sky light in the scene: the sun, sky and fog part of the looks has nothing to change (post-processing still works).", b);
        }
    }

    static class StormDirectorFinder
    {
        public static bool None() => Ages.Storm.Editor.StormEditorKit.FindDirector() == null;
    }

    [CustomEditor(typeof(StormHouseLight))]
    [CanEditMultipleObjects]
    public sealed class StormHouseLightEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var h = (StormHouseLight)target;
            bool any = h.lights != null && h.lights.Any(l => l != null);
            if (!any && h.GetComponentInChildren<Light>(true) == null && (h.glowRenderers == null || h.glowRenderers.Length == 0))
                yield return AgesIssue.Warning("This house has no lights or glowing parts: switching the power does nothing here.", h);
        }
    }

    [CustomEditor(typeof(StormLightsRestore))]
    [CanEditMultipleObjects]
    public sealed class StormLightsRestoreEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var w = (StormLightsRestore)target;
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() => { if (Application.isPlaying) w.PowerOut(); else LookPreview.PowerOut(w); }) { text = "Power out" });
            row.Add(new Button(() => { if (Application.isPlaying) w.BeginRestore(); else LookPreview.Restore(w); }) { text = "Lights back on", tooltip = "Plays the wave: streets light up one after another." });
            row.Add(new Button(() => { LookPreview.StopAll(); w.ResetToPowered(); }) { text = "Reset" });
            body.Add(row);
            var info = new Label();
            info.AddToClassList("ages-muted");
            info.schedule.Execute(() => info.text = $"{w.HouseCount} house lights, about {w.RestoreDuration:0} s to restore").Every(500);
            body.Add(info);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (StormLightsRestore)target;
            if (w.HouseCount == 0)
            {
                int n = LookEditorKit.UnmarkedLightCount();
                var issue = AgesIssue.Warning("No house lights in the scene: there is nothing to switch.", w);
                if (n > 0) issue.WithFix($"Mark the {n} point and spot lights as house lights", () => LookEditorKit.MarkHouseLights());
                yield return issue;
            }
        }
    }
}
