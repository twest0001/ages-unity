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

namespace Ages.Gameplay.Editor
{
    /// <summary>Every gameplay asset: its fields, the cook state, and the cook error as an inline issue.</summary>
    [CustomEditor(typeof(GameplayAsset), true), CanEditMultipleObjects]
    public class GameplayAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var stats = new StatsPanel();
            var asset = (GameplayAsset)target;
            string state;
            try { state = StatsPanel.Bytes(asset.Blob.Length); }
            catch (Exception) { state = "not cooked"; }
            stats.Set("Cooked", state);
            stats.Set("Id", asset.Id.ToString("x"));
            body.Add(stats);
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (GameplayAsset)target;
            string error = null;
            try { asset.Recook(); }
            catch (InvalidOperationException e) { error = e.Message; }
            if (error != null) yield return AgesIssue.Error(error, asset);
        }
    }

    [CustomEditor(typeof(TargetingPresetAsset)), CanEditMultipleObjects]
    public sealed class TargetingPresetInspector : GameplayAssetInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            base.BuildBody(body);
            var add = new Button { text = "Add task" };
            add.clicked += () =>
            {
                var menu = new GenericMenu();
                foreach (var type in TypeCache.GetTypesDerivedFrom<TargetingTask>().Where(t => !t.IsAbstract).OrderBy(t => t.Name))
                {
                    var picked = type;
                    menu.AddItem(new GUIContent(ObjectNames.NicifyVariableName(picked.Name)), false, () =>
                    {
                        var preset = (TargetingPresetAsset)target;
                        AgesUndo.Modify(preset, "Add targeting task", () => preset.tasks.Add((TargetingTask)Activator.CreateInstance(picked)));
                        serializedObject.Update();
                        Revalidate();
                    });
                }
                menu.ShowAsContext();
            };
            body.Add(add);
        }
    }

    [CustomEditor(typeof(ConditionQueryAsset)), CanEditMultipleObjects]
    public sealed class ConditionQueryInspector : GameplayAssetInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            base.BuildBody(body);
            var reading = new HelpBox("", HelpBoxMessageType.None);
            body.Add(reading);
            void Refresh()
            {
                var asset = (ConditionQueryAsset)target;
                try
                {
                    // The library's own reading of the expression, so brackets and NOT match evaluation.
                    GameplaySystem.Open();
                    asset.Recook();
                    asset.Register();
                    reading.messageType = HelpBoxMessageType.None;
                    reading.text = GameplaySystem.Describe(asset.Id);
                }
                catch (Exception e)
                {
                    reading.messageType = HelpBoxMessageType.Warning;
                    reading.text = e.Message;
                }
            }
            Refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
        }
    }

    /// <summary>Gameplay tags on a targetable object (at most seven are used).</summary>
    [CustomEditor(typeof(AgesTargetable)), CanEditMultipleObjects]
    public sealed class AgesTargetableInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var t = (AgesTargetable)target;
            if (t.tags == null || t.tags.Length == 0)
                yield return AgesIssue.Info("No tags: only presets with no class filter can pick this object.", t).At("tags");
            else
            {
                if (t.tags.Length > 7)
                    yield return AgesIssue.Error($"{t.tags.Length} tags: only the first seven are used.", t).At("tags")
                        .WithFix("Trim to 7", () => AgesUndo.Modify(t, "Trim tags", () => Array.Resize(ref t.tags, 7)));
                if (t.tags.Any(string.IsNullOrWhiteSpace))
                    yield return AgesIssue.Warning("A tag is empty.", t).At("tags")
                        .WithFix("Remove empty", () => AgesUndo.Modify(t, "Remove empty tags", () => t.tags = t.tags.Where(s => !string.IsNullOrWhiteSpace(s)).ToArray()));
            }
        }
    }
}
