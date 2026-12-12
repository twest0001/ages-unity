// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;

namespace Ages.SmartObjects.EditorTools
{
    /// <summary>Tags with a parent picker, a hierarchy preview and live checks. Every edit is undoable.</summary>
    [CustomEditor(typeof(TagRegistry))]
    public sealed class TagRegistryEditor : Editor
    {
        public const string NoParent = "(root)";

        VisualElement _rows;
        HelpBox _problems;
        Label _tree;
        string _signature;

        SerializedProperty Tags => serializedObject.FindProperty("tags");

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            _problems = new HelpBox("", HelpBoxMessageType.Warning);
            root.Add(_problems);
            _rows = new VisualElement();
            root.Add(_rows);
            root.Add(new Button(() => Add("tag", "")) { text = "Add tag" });
            var preview = new Foldout { text = "Hierarchy", value = true };
            _tree = new Label { enableRichText = false };
            preview.Add(_tree);
            root.Add(preview);
            root.TrackSerializedObjectValue(serializedObject, _ => Refresh());
            _signature = null;
            Refresh();
            return root;
        }

        string Name(int i) => Tags.GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue;
        string Parent(int i) => Tags.GetArrayElementAtIndex(i).FindPropertyRelative("parent").stringValue;

        public int Add(string baseName, string parent)
        {
            serializedObject.Update();
            var names = new HashSet<string>(Enumerable.Range(0, Tags.arraySize).Select(Name));
            string name = baseName;
            for (int n = 2; names.Contains(name); n++) name = baseName + n;
            int i = Tags.arraySize++;
            var element = Tags.GetArrayElementAtIndex(i);
            element.FindPropertyRelative("name").stringValue = name;
            element.FindPropertyRelative("parent").stringValue = parent;
            // The new element is a copy of the last one; reset what the row does not show.
            element.FindPropertyRelative("comment").stringValue = "";
            element.FindPropertyRelative("commonReplicated").boolValue = false;
            serializedObject.ApplyModifiedProperties();
            Refresh();
            return i;
        }

        /// <summary>Renames a tag and repoints its children. Templates refer to tags by name and are not edited.</summary>
        public bool Rename(int index, string name)
        {
            serializedObject.Update();
            string old = Name(index);
            if (name == old) return true;
            for (int i = 0; i < Tags.arraySize; i++)
                if (i != index && Name(i) == name) return false;
            Tags.GetArrayElementAtIndex(index).FindPropertyRelative("name").stringValue = name;
            for (int i = 0; i < Tags.arraySize; i++)
                if (old.Length > 0 && Parent(i) == old)
                    Tags.GetArrayElementAtIndex(i).FindPropertyRelative("parent").stringValue = name;
            serializedObject.ApplyModifiedProperties();
            Refresh();
            return true;
        }

        void SetParent(int index, string parent)
        {
            serializedObject.Update();
            Tags.GetArrayElementAtIndex(index).FindPropertyRelative("parent").stringValue = parent;
            serializedObject.ApplyModifiedProperties();
            Refresh();
        }

        void Remove(int index)
        {
            serializedObject.Update();
            Tags.DeleteArrayElementAtIndex(index);
            serializedObject.ApplyModifiedProperties();
            Refresh();
        }

        void Refresh()
        {
            if (_rows == null || target == null) return;
            serializedObject.Update();
            var all = Enumerable.Range(0, Tags.arraySize).Select(i => (name: Name(i), parent: Parent(i))).ToList();

            var signature = string.Join("\n", all.Select(t => t.name + "<" + t.parent));
            if (signature == _signature) return;
            _signature = signature;

            _rows.Clear();
            for (int i = 0; i < all.Count; i++)
            {
                int index = i;
                var row = new VisualElement { style = { flexDirection = FlexDirection.Row } };
                var name = new TextField { value = all[i].name, isDelayed = true, style = { flexGrow = 1 } };
                name.RegisterValueChangedCallback(e =>
                {
                    if (!Rename(index, e.newValue)) name.SetValueWithoutNotify(e.previousValue);
                });
                var choices = new List<string> { NoParent };
                choices.AddRange(all.Where((t, k) => k != index && t.name.Length > 0).Select(t => t.name));
                string current = all[i].parent.Length == 0 ? NoParent : all[i].parent;
                if (!choices.Contains(current)) choices.Add(current);
                var parent = new DropdownField(choices, current) { style = { width = 160 } };
                parent.RegisterValueChangedCallback(e => SetParent(index, e.newValue == NoParent ? "" : e.newValue));
                row.Add(name);
                row.Add(parent);
                row.Add(new Button(() => Add("tag", all[index].name)) { text = "+", tooltip = "Add a child tag" });
                row.Add(new Button(() => Remove(index)) { text = "−", tooltip = "Remove" });
                _rows.Add(row);
            }

            var problems = Problems((TagRegistry)target);
            _problems.text = string.Join("\n", problems);
            _problems.style.display = problems.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _tree.text = Hierarchy(all);
        }

        public static List<string> Problems(TagRegistry registry)
        {
            var problems = new List<string>();
            var names = new HashSet<string>();
            foreach (var t in registry.tags)
            {
                if (string.IsNullOrEmpty(t.name)) problems.Add("A tag has no name.");
                else if (!names.Add(t.name)) problems.Add($"'{t.name}' is listed twice.");
            }
            foreach (var t in registry.tags)
                if (!string.IsNullOrEmpty(t.parent) && !names.Contains(t.parent))
                    problems.Add($"'{t.name}' has unknown parent '{t.parent}'.");
            try { registry.Definitions(); }
            catch (InvalidOperationException e) { problems.Add(e.Message); }
            return problems;
        }

        static string Hierarchy(List<(string name, string parent)> all)
        {
            var text = new StringBuilder();
            var seen = new HashSet<string>();
            var names = new HashSet<string>(all.Select(t => t.name));

            void Walk(string name, int depth)
            {
                if (!seen.Add(name)) return;
                text.Append(' ', depth * 4).AppendLine(name);
                foreach (var t in all)
                    if (t.parent == name) Walk(t.name, depth + 1);
            }
            foreach (var t in all)
                if (t.parent.Length == 0 || !names.Contains(t.parent)) Walk(t.name, 0);
            return text.ToString().TrimEnd();
        }
    }
}
