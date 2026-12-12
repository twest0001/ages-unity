// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.UiFlow.EditorTools
{
    public static class UiFlowValidation
    {
        public static IEnumerable<AgesIssue> Check(UiActionSet set)
        {
            var names = new HashSet<string>();
            foreach (var a in set.actions)
            {
                if (string.IsNullOrEmpty(a.name))
                {
                    var bad = a;
                    yield return AgesIssue.Error("An action has no name.", set).WithFix("Remove", () =>
                    {
                        Undo.RecordObject(set, "Remove action");
                        set.actions.Remove(bad);
                        EditorUtility.SetDirty(set);
                    });
                    continue;
                }
                if (!names.Add(a.name)) yield return AgesIssue.Error($"Action '{a.name}' is defined twice: rename or delete one of them.", set);
                foreach (var type in new[] { UiInputType.KeyboardAndMouse, UiInputType.Gamepad })
                    if (!a.keys.Exists(k => k.inputType == type && !string.IsNullOrEmpty(k.key)))
                        yield return AgesIssue.Warning($"Action '{a.name}' has no {type} key: add a key for {type} to the action.", set);
            }
        }

        public static IEnumerable<AgesIssue> Check(UiActionSet actions, UiGlyphSet glyphs)
        {
            foreach (var a in actions.actions)
                foreach (var k in a.keys)
                {
                    if (string.IsNullOrEmpty(k.key) || k.inputType != UiInputType.Gamepad) continue;
                    if (!glyphs.glyphs.Exists(g => g.key == k.key && g.sprite != null))
                        yield return AgesIssue.Warning($"No glyph for {k.key} ({a.name}): add a sprite for that key to the glyph set.", glyphs);
                }
        }

        public static IEnumerable<AgesIssue> Check(UiScreenAsset screen)
        {
            if (screen.template == null)
                yield return AgesIssue.Error($"{screen.name} has no UXML template: assign a UXML file to Template.", screen);
            else if (string.IsNullOrEmpty(screen.defaultFocus))
                yield return AgesIssue.Info($"{screen.name} focuses its first focusable element.", screen);
        }

        public static IEnumerable<AgesIssue> Check(AgesUiFlowPlayer player)
        {
            if (player.actions == null) yield return AgesIssue.Warning("No action set: screens get no keys.", player)
                .WithFix("Create action set", () => AgesFixes.Assign(player, "actions", AgesFixes.CreateAsset<UiActionSet>("UI Flow")));
            else if (!string.IsNullOrEmpty(player.backAction) && !player.actions.actions.Exists(a => a.name == player.backAction))
                yield return AgesIssue.Error($"The action set has no '{player.backAction}' action.", player).WithFix("Add it", () =>
                {
                    Undo.RecordObject(player.actions, "Add back action");
                    player.actions.actions.Add(UiFlowMenus.BackAction(player.backAction));
                    EditorUtility.SetDirty(player.actions);
                });
        }

        public static List<AgesIssue> All()
        {
            var issues = new List<AgesIssue>();
            var sets = Load<UiActionSet>();
            foreach (var set in sets) issues.AddRange(Check(set));
            foreach (var glyphs in Load<UiGlyphSet>())
                foreach (var set in sets) issues.AddRange(Check(set, glyphs));
            foreach (var screen in Load<UiScreenAsset>()) issues.AddRange(Check(screen));
            foreach (var player in Object.FindObjectsByType<AgesUiFlowPlayer>()) issues.AddRange(Check(player));
            return issues;
        }

        public static List<T> Load<T>() where T : Object
        {
            var result = new List<T>();
            foreach (var guid in AssetDatabase.FindAssets("t:" + typeof(T).Name))
            {
                var asset = AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(guid));
                if (asset != null) result.Add(asset);
            }
            return result;
        }

        [MenuItem("Tools/AGES/UI Flow/Validate All")]
        static void ValidateAll()
        {
            var issues = All();
            foreach (var i in issues) Debug.Log("[ages] uiflow: " + i.Message, i.Context);
            Debug.Log($"[ages] uiflow: {issues.Count} issue(s).");
        }
    }
}
