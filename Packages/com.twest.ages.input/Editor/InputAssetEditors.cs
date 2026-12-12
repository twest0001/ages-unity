// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.InputMapping.EditorTools
{
    [CustomEditor(typeof(AgesInputAction))]
    [CanEditMultipleObjects]
    sealed class AgesInputActionEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => InputValidation.Issues((AgesInputAction)target);
    }

    [CustomEditor(typeof(AgesInputContext))]
    [CanEditMultipleObjects]
    sealed class AgesInputContextEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => InputValidation.Issues((AgesInputContext)target);
    }

    /// <summary>What is wrong with an asset, as the inspectors and Validate All report it.</summary>
    public static class InputValidation
    {
        public static IEnumerable<AgesIssue> Issues(AgesInputAction a)
        {
            foreach (var i in Chain(a, a.modifiers?.Cast<object>(), a.triggers, a.valueType)) yield return i;
        }

        public static IEnumerable<AgesIssue> Issues(AgesInputContext c)
        {
            var seen = new HashSet<(AgesInputAction, string)>();
            int index = 0;
            foreach (var m in c.AllMappings())
            {
                int n = index++;
                if (m.action == null)
                {
                    yield return AgesIssue.Error($"Mapping {n} has no action and is skipped. Assign one.", c);
                    continue;
                }
                uint id = InputKeys.Id(m.key);
                if (id != 0 && id != InputKeys.AnyId && !InputKeys.TryGet(id, out _))
                    yield return AgesIssue.Error($"'{m.key}' is not a known key. Pick one from the list in that mapping.", c);
                if (n < c.mappings.Count && !string.IsNullOrEmpty(m.key) && !seen.Add((m.action, m.key)))
                    yield return AgesIssue.Warning($"{m.action.name} is mapped to {m.key} twice.", c);
                foreach (var i in Chain(c, m.modifiers?.Cast<object>(), m.triggers, m.action.valueType)) yield return i;
            }
        }

        static IEnumerable<AgesIssue> Chain(Object owner, IEnumerable<object> modifiers,
            List<InputTriggerSettings> triggers, InputValueType type)
        {
            var list = modifiers?.ToList() ?? new List<object>();
            if (list.Any(m => m == null) || (triggers != null && triggers.Any(t => t == null)))
                yield return AgesIssue.Warning("An empty modifier or trigger is ignored. Choose its type or remove it.", owner);
            if (list.Count > 16 || triggers?.Count > 16)
                yield return AgesIssue.Error("At most 16 modifiers and 16 triggers per list.", owner);
            if (type == InputValueType.Bool && list.Any(m => m is ScalarModifier || m is DeadZoneModifier))
                yield return AgesIssue.Warning("Dead zone and scalar do nothing to a Bool value.", owner);
            foreach (var m in list.OfType<DeadZoneModifier>())
                if (m.upperThreshold <= m.lowerThreshold)
                    yield return AgesIssue.Error("A dead zone's upper threshold must be above its lower one.", owner)
                    .WithFix("Set upper threshold to 1", () => AgesUndo.Modify(owner, "Fix dead zone", () => { m.lowerThreshold = Mathf.Clamp(m.lowerThreshold, 0f, 0.9f); m.upperThreshold = 1f; }));
            foreach (var t in triggers?.OfType<ChordTrigger>() ?? Enumerable.Empty<ChordTrigger>())
                if (t.chordAction == null)
                    yield return AgesIssue.Error("A chord trigger needs its chord action: assign the action that must be held, or remove the trigger.", owner);
        }

        [MenuItem("Tools/AGES/Input Mapping/Validate All")]
        public static void ValidateAll()
        {
            int problems = 0;
            foreach (var guid in AssetDatabase.FindAssets("t:AgesInputAction t:AgesInputContext"))
            {
                var asset = AssetDatabase.LoadMainAssetAtPath(AssetDatabase.GUIDToAssetPath(guid));
                var issues = asset is AgesInputAction a ? Issues(a) : Issues((AgesInputContext)asset);
                foreach (var i in issues)
                {
                    problems++;
                    Debug.LogWarning($"[ages] input: {asset.name}: {i.Message}", asset);
                }
            }
            Debug.Log($"[ages] input: validated, {problems} problem(s).");
        }

        [MenuItem("GameObject/AGES/Input Mapping/Input Player", false, 10)]
        static void CreatePlayer(MenuCommand command)
        {
            var go = new GameObject("Input Player");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<AgesPlayerInput>();
            Undo.RegisterCreatedObjectUndo(go, "Create Input Player");
            Selection.activeObject = go;
        }
    }
}

namespace Ages.InputMapping.EditorTools
{
    [UnityEditor.CustomEditor(typeof(AgesPlayerInput))]
    sealed class AgesPlayerInputEditor : Ages.EditorKit.AgesInspector
    {
        protected override System.Collections.Generic.IEnumerable<Ages.EditorKit.AgesIssue> Validate(UnityEngine.Object target)
        {
            var p = (AgesPlayerInput)target;
            var contexts = new UnityEditor.SerializedObject(p).FindProperty("contexts");
            if (contexts != null && contexts.arraySize == 0)
                yield return Ages.EditorKit.AgesIssue.Warning("No mapping context is assigned, so this player produces no actions. Add one under Contexts.", p)
                    .WithFix("Create mapping context", () =>
                    {
                        var context = Ages.EditorKit.AgesFixes.CreateAsset<AgesInputContext>("Input");
                        var so = new UnityEditor.SerializedObject(p);
                        var list = so.FindProperty("contexts");
                        list.arraySize++;
                        list.GetArrayElementAtIndex(list.arraySize - 1).FindPropertyRelative("context").objectReferenceValue = context;
                        so.ApplyModifiedProperties();
                    });
        }
    }
}
