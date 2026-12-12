// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky;
using Ages.Sky.Components;
using Ages.Water;
using Ages.Wind;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Storm.Editor
{
    [CustomEditor(typeof(StormTimeline))]
    [CanEditMultipleObjects]
    public sealed class StormTimelineEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var type = new EnumField("Storm type", StormType.Thunderstorm);
            type.AddToClassList("ages-grow");
            type.tooltip = "Pick a storm type and press Fill phases to start from its phases. You can edit every phase afterwards.";
            if (target is StormTimeline t0) type.SetValueWithoutNotify(t0.stormType);
            row.Add(type);
            row.Add(new Button(() =>
            {
                foreach (var o in targets.OfType<StormTimeline>())
                {
                    Undo.RecordObject(o, "Fill storm phases");
                    StormPresets.Fill(o, (StormType)type.value);
                    EditorUtility.SetDirty(o);
                }
                serializedObject.Update();
                Revalidate();
            }) { text = "Fill phases", tooltip = "Replace the phases with those of the chosen storm type (undoable)." });
            body.Add(row);
            var info = new Label();
            info.AddToClassList("ages-muted");
            void Describe() => info.text = StormPresets.Describe((StormType)type.value);
            type.RegisterValueChangedCallback(_ => Describe());
            Describe();
            body.Add(info);
            AddFields(body);
            var summary = new Label();
            summary.AddToClassList("ages-muted");
            void Sum()
            {
                if (target is StormTimeline t) summary.text = $"{t.phases.Count} phases, {t.TotalDuration / 60f:0.0} minutes";
            }
            Sum();
            body.TrackSerializedObjectValue(serializedObject, _ => Sum());
            body.Add(summary);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var t = (StormTimeline)target;
            foreach (var p in t.Problems())
            {
                var issue = AgesIssue.Warning(p, t);
                if (t.phases.Count == 0)
                    issue.WithFix("Fill with Thunderstorm", () => { Undo.RecordObject(t, "Fill storm phases"); StormPresets.Fill(t, StormType.Thunderstorm); EditorUtility.SetDirty(t); });
                yield return issue;
            }
        }
    }

    [CustomEditor(typeof(StormDirector))]
    [CanEditMultipleObjects]
    public sealed class StormDirectorEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var d = (StormDirector)target;
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() => StormDirectorWindow.Open(d)) { text = "Open Storm Director", tooltip = "Timeline, preview and live storm values." });
            row.Add(new Button(() => { if (Application.isPlaying) d.Play(); else StormPreview.Play(d); }) { text = "Play" });
            row.Add(new Button(() => StormPreview.Pause(d)) { text = "Pause" });
            row.Add(new Button(() => { if (Application.isPlaying) d.Stop(); else { StormPreview.Scrub(d, 0); StormPreview.Pause(d); } }) { text = "Rewind" });
            row.Add(new Button(() => { if (Application.isPlaying) d.Pause(); StormPreview.Stop(); }) { text = "End preview", tooltip = "Puts the clouds, wind, water and rain back as they were." });
            body.Add(row);
            var slider = new Slider("Preview time", 0f, Mathf.Max(1f, d.Duration)) { showInputField = true };
            slider.RegisterValueChangedCallback(e => { if (e.newValue != d.Time) StormPreview.Scrub(d, e.newValue); });
            slider.schedule.Execute(() => { slider.highValue = Mathf.Max(1f, d.Duration); slider.SetValueWithoutNotify(d.Time); }).Every(200);
            body.Add(slider);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var d = (StormDirector)target;
            if (d.timeline == null)
                yield return AgesIssue.Error("No storm timeline. Pick a storm type to create one.", d)
                    .WithFix("Create Thunderstorm timeline", () => { Undo.RecordObject(d, "Create storm timeline"); d.timeline = StormEditorKit.CreateTimelineAsset(StormType.Thunderstorm); EditorUtility.SetDirty(d); });
            else if (d.timeline.phases.Count == 0)
                yield return AgesIssue.Error("The timeline has no phases.", d.timeline)
                    .WithFix("Fill with Thunderstorm", () => { Undo.RecordObject(d.timeline, "Fill storm phases"); StormPresets.Fill(d.timeline, StormType.Thunderstorm); EditorUtility.SetDirty(d.timeline); });
            if (Object.FindObjectsByType<StormDirector>(FindObjectsSortMode.None).Length > 1)
                yield return AgesIssue.Warning("More than one Storm Director in the scene: drivers follow the first one.", d);
            if (!Missing<StormPrecipitationDriver>() && !Missing<StormSkyDriver>() && !Missing<StormWindDriver>()) yield break;
            if (Missing<StormPrecipitationDriver>())
                yield return AgesIssue.Info("No rain driver: the storm will not make rain, hail or ice.", d).WithFix("Add rain driver", () => StormEditorKit.EnsureDriver<StormPrecipitationDriver>(d));
            if (Missing<StormSkyDriver>() && Object.FindAnyObjectByType<AgesVolumetricClouds>() != null)
                yield return AgesIssue.Info("There are volumetric clouds but no sky driver: the clouds will not follow the storm.", d).WithFix("Add sky driver", () => StormEditorKit.EnsureDriver<StormSkyDriver>(d));
            if (Missing<StormWindDriver>() && Object.FindAnyObjectByType<WindWorld>() != null)
                yield return AgesIssue.Info("There is a wind world but no wind driver: the wind will not follow the storm.", d).WithFix("Add wind driver", () => StormEditorKit.EnsureDriver<StormWindDriver>(d));
        }

        static bool Missing<T>() where T : Object => Object.FindAnyObjectByType<T>() == null;
    }

    [CustomEditor(typeof(StormDriver), true)]
    [CanEditMultipleObjects]
    public sealed class StormDriverEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            switch (target)
            {
                case StormSkyDriver sky when sky.clouds == null && SkyRegistry<AgesVolumetricClouds>.First == null && Object.FindAnyObjectByType<AgesVolumetricClouds>() == null:
                    yield return AgesIssue.Warning("No volumetric clouds in the scene: nothing for the sky driver to move. Add a sky first (Hub > Sky > Set up).", sky);
                    break;
                case StormWindDriver wind when wind.world == null && WindWorld.Main == null && Object.FindAnyObjectByType<WindWorld>() == null:
                    yield return AgesIssue.Warning("No wind world in the scene: the wind driver has nothing to set.", wind)
                        .WithFix("Add a Wind World", () =>
                        {
                            var go = new GameObject("Wind World");
                            Undo.RegisterCreatedObjectUndo(go, "Add Wind World");
                            Undo.AddComponent<WindWorld>(go);
                        });
                    break;
                case StormPrecipitationDriver rain when rain.material == null:
                    yield return AgesIssue.Info("No drop material: one is made when the scene runs, but a saved material is safer in a build.", rain)
                        .WithFix("Create drop material", () => { Undo.RecordObject(rain, "Create drop material"); rain.material = StormEditorKit.EnsureDropMaterial(); EditorUtility.SetDirty(rain); });
                    break;
                case StormWaterDriver water when (water.waterBodies == null || water.waterBodies.Length == 0) && (water.floodObjects == null || water.floodObjects.Length == 0):
                    var bodies = Object.FindObjectsByType<AgesWaterVolume>(FindObjectsSortMode.None);
                    var issue = AgesIssue.Warning("No water bodies or flood objects are listed: the flood has nothing to raise.", water);
                    if (bodies.Length > 0)
                        issue.WithFix($"Add all {bodies.Length} water bodies in the scene", () => { Undo.RecordObject(water, "Add water bodies"); water.waterBodies = bodies; EditorUtility.SetDirty(water); });
                    yield return issue;
                    break;
            }
        }
    }
}
