// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.SmartObjects.EditorTools
{
    [CustomEditor(typeof(SmartObjectTemplate))]
    public sealed class SmartObjectTemplateEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var problems = new HelpBox("", HelpBoxMessageType.Warning);
            root.Add(problems);
            root.Add(new PropertyField(serializedObject.FindProperty("slots")));
            root.Add(new HelpBox("To place slots by hand, select a GameObject that uses this template and turn on " +
                                 "\"Edit slots in the Scene view\".", HelpBoxMessageType.Info));

            void Check()
            {
                if (target == null) return;
                var found = Problems((SmartObjectTemplate)target);
                problems.text = string.Join("\n", found);
                problems.style.display = found.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            }
            root.TrackSerializedObjectValue(serializedObject, _ => Check());
            Check();
            return root;
        }

        public static List<string> Problems(SmartObjectTemplate template)
        {
            var problems = new List<string>();
            int count = template.slots.Count;
            if (count == 0) problems.Add("Add at least one slot.");
            if (count > AgesSobjH.AGES_SOBJ_MAX_SLOTS) problems.Add($"At most {AgesSobjH.AGES_SOBJ_MAX_SLOTS} slots, there are {count}.");
            for (int i = 0; i < count; i++)
                if ((template.slots[i].tags?.Length ?? 0) > AgesSobjH.AGES_SOBJ_MAX_TAGS)
                    problems.Add($"Slot {i}: at most {AgesSobjH.AGES_SOBJ_MAX_TAGS} tags.");
            return problems;
        }

        /// <summary>Creates a one-slot template asset at a path the user picks.</summary>
        public static SmartObjectTemplate CreateAsset(string defaultName)
        {
            string path = EditorUtility.SaveFilePanelInProject("New smart object template", defaultName, "asset", "");
            if (string.IsNullOrEmpty(path)) return null;
            var template = CreateInstance<SmartObjectTemplate>();
            template.slots.Add(new SmartObjectTemplate.Slot { position = new Vector3(0, 0, 0.5f), tags = new string[0] });
            AssetDatabase.CreateAsset(template, path);
            return template;
        }
    }
}
