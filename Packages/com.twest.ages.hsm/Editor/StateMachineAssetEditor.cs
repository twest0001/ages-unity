// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Hsm.EditorTools
{
    /// <summary>
    /// The state tree as a tree. Renaming a state repoints its children and the
    /// transitions that target it; every edit is undoable. In Play Mode each state
    /// shows how many instances are in it, and edits can be pushed to them.
    /// </summary>
    [CustomEditor(typeof(StateMachineAsset))]
    public sealed class StateMachineAssetEditor : Editor
    {
        TreeView _tree;
        VisualElement _detail;
        HelpBox _problems;
        Button _apply;
        Label _live;
        int _selected = -1;
        string _signature;
        readonly Dictionary<string, int> _counts = new Dictionary<string, int>();

        SerializedProperty States => serializedObject.FindProperty("states");
        StateMachineAsset Asset => (StateMachineAsset)target;

        SerializedProperty State(int i) => States.GetArrayElementAtIndex(i);
        string Name(int i) => State(i).FindPropertyRelative("name").stringValue;
        string Parent(int i) => State(i).FindPropertyRelative("parent").stringValue;

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            _problems = new HelpBox("", HelpBoxMessageType.Error);
            root.Add(_problems);

            var parameters = new Foldout { text = "Parameters", value = false };
            parameters.Add(new PropertyField(serializedObject.FindProperty("parameters")));
            root.Add(parameters);

            var bar = new VisualElement { style = { flexDirection = FlexDirection.Row, marginTop = 4 } };
            bar.Add(new Button(() => Select(AddState(_selected >= 0 ? Name(_selected) : RootName()))) { text = "Add child" });
            bar.Add(new Button(() => { if (_selected >= 0) { DeleteState(_selected); Select(-1); } }) { text = "Delete" });
            bar.Add(new Button(() => Select(MoveState(_selected, -1))) { text = "Up", tooltip = "Try before the sibling above" });
            bar.Add(new Button(() => Select(MoveState(_selected, 1))) { text = "Down" });
            root.Add(bar);

            _tree = new TreeView { fixedItemHeight = 18, style = { minHeight = 160, maxHeight = 360 } };
            _tree.makeItem = () => new Label();
            _tree.bindItem = (element, row) =>
            {
                int i = _tree.GetItemDataForIndex<int>(row);
                var label = (Label)element;
                if (i >= States.arraySize) { label.text = ""; return; }
                var tasks = State(i).FindPropertyRelative("tasks");
                string kinds = string.Join(", ", Enumerable.Range(0, tasks.arraySize)
                    .Select(k => tasks.GetArrayElementAtIndex(k).FindPropertyRelative("kind").stringValue));
                _counts.TryGetValue(Name(i), out int here);
                label.text = Name(i) + (kinds.Length > 0 ? $"   [{kinds}]" : "") + (here > 0 ? $"   ● {here}" : "");
            };
            _tree.selectionChanged += picked =>
            {
                foreach (var item in picked)
                    if (item is int i && i != _selected)
                    {
                        _selected = i;
                        ShowDetail();
                    }
            };
            root.Add(_tree);

            _detail = new VisualElement { style = { marginTop = 6 } };
            root.Add(_detail);

            _live = new Label();
            root.Add(_live);
            _apply = new Button(ApplyToRunning) { text = "Apply to running machines (they restart from the root)" };
            root.Add(_apply);

            root.TrackSerializedObjectValue(serializedObject, _ => Refresh());
            root.schedule.Execute(UpdateLive).Every(250);
            _signature = null;
            Refresh();
            UpdateLive();
            return root;
        }

        // ---- operations ----------------------------------------------------

        string RootName()
        {
            serializedObject.Update();
            for (int i = 0; i < States.arraySize; i++)
                if (string.IsNullOrEmpty(Parent(i))) return Name(i);
            return "";
        }

        /// <summary>Appends a state under `parent` (empty: the root). Returns its index.</summary>
        public int AddState(string parent)
        {
            serializedObject.Update();
            var names = new HashSet<string>(Enumerable.Range(0, States.arraySize).Select(Name));
            string name = string.IsNullOrEmpty(parent) ? "root" : "state";
            for (int n = 2; names.Contains(name); n++) name = "state" + n;
            int i = States.arraySize++; // starts as a copy of the last one
            var s = State(i);
            s.FindPropertyRelative("name").stringValue = name;
            s.FindPropertyRelative("parent").stringValue = parent;
            s.FindPropertyRelative("randomChildren").boolValue = false;
            s.FindPropertyRelative("completeAll").boolValue = false;
            s.FindPropertyRelative("tasks").ClearArray();
            s.FindPropertyRelative("enterConditions").ClearArray();
            s.FindPropertyRelative("transitions").ClearArray();
            serializedObject.ApplyModifiedProperties();
            Refresh();
            return i;
        }

        /// <summary>False if the name is empty or taken.</summary>
        public bool RenameState(int index, string name)
        {
            serializedObject.Update();
            string old = Name(index);
            if (name == old) return true;
            if (string.IsNullOrEmpty(name)) return false;
            for (int i = 0; i < States.arraySize; i++)
                if (i != index && Name(i) == name) return false;
            State(index).FindPropertyRelative("name").stringValue = name;
            for (int i = 0; i < States.arraySize; i++)
            {
                if (Parent(i) == old) State(i).FindPropertyRelative("parent").stringValue = name;
                var transitions = State(i).FindPropertyRelative("transitions");
                for (int t = 0; t < transitions.arraySize; t++)
                {
                    var target = transitions.GetArrayElementAtIndex(t).FindPropertyRelative("target");
                    if (target.stringValue == old) target.stringValue = name;
                }
            }
            serializedObject.ApplyModifiedProperties();
            Refresh();
            return true;
        }

        /// <summary>Deletes a state and everything under it.</summary>
        public void DeleteState(int index)
        {
            serializedObject.Update();
            var doomed = new HashSet<string> { Name(index) };
            for (bool more = true; more;)
            {
                more = false;
                for (int i = 0; i < States.arraySize; i++)
                    if (doomed.Contains(Parent(i)) && doomed.Add(Name(i))) more = true;
            }
            for (int i = States.arraySize - 1; i >= 0; i--)
                if (doomed.Contains(Name(i))) States.DeleteArrayElementAtIndex(i);
            serializedObject.ApplyModifiedProperties();
            Refresh();
        }

        /// <summary>Swaps with the previous or next sibling (order is selection priority).</summary>
        public int MoveState(int index, int direction)
        {
            serializedObject.Update();
            if (index < 0 || index >= States.arraySize) return index;
            for (int i = index + direction; i >= 0 && i < States.arraySize; i += direction)
                if (Parent(i) == Parent(index))
                {
                    States.MoveArrayElement(index, i);
                    States.MoveArrayElement(i + (index > i ? 1 : -1), index);
                    serializedObject.ApplyModifiedProperties();
                    Refresh();
                    return i;
                }
            return index;
        }

        void SetParentOf(int index, string parent)
        {
            serializedObject.Update();
            State(index).FindPropertyRelative("parent").stringValue = parent;
            serializedObject.ApplyModifiedProperties();
            Refresh();
        }

        public void Select(int index)
        {
            _selected = index;
            if (_tree != null && index >= 0) _tree.SetSelectionByIdWithoutNotify(new[] { index });
            else _tree?.ClearSelection();
            ShowDetail();
        }

        // ---- views ---------------------------------------------------------

        void Refresh()
        {
            if (_tree == null || target == null) return;
            serializedObject.Update();
            var problem = Problem(Asset);
            _problems.text = problem ?? "";
            _problems.style.display = problem == null ? DisplayStyle.None : DisplayStyle.Flex;

            var signature = string.Join("\n", Enumerable.Range(0, States.arraySize).Select(i => Name(i) + "<" + Parent(i)));
            if (signature == _signature)
            {
                _tree.RefreshItems();
                return;
            }
            _signature = signature;
            if (_selected >= States.arraySize) _selected = -1;

            var names = new HashSet<string>(Enumerable.Range(0, States.arraySize).Select(Name));
            var placed = new HashSet<int>();
            TreeViewItemData<int> Item(int i)
            {
                placed.Add(i);
                var children = new List<TreeViewItemData<int>>();
                for (int k = 0; k < States.arraySize; k++)
                    if (!placed.Contains(k) && Name(i).Length > 0 && Parent(k) == Name(i)) children.Add(Item(k));
                return new TreeViewItemData<int>(i, i, children);
            }
            var roots = new List<TreeViewItemData<int>>();
            for (int i = 0; i < States.arraySize; i++)
                if (!placed.Contains(i) && (Parent(i).Length == 0 || !names.Contains(Parent(i)))) roots.Add(Item(i));
            for (int i = 0; i < States.arraySize; i++)
                if (!placed.Contains(i)) roots.Add(Item(i)); // a parent cycle: still editable
            _tree.SetRootItems(roots);
            _tree.Rebuild();
            _tree.ExpandAll();
            Select(_selected);
        }

        void ShowDetail()
        {
            if (_detail == null) return;
            _detail.Unbind();
            _detail.Clear();
            serializedObject.Update();
            if (_selected < 0 || _selected >= States.arraySize)
            {
                _detail.Add(new Label("Select a state to edit it."));
                return;
            }
            int index = _selected;
            var s = State(index);

            var name = new TextField("Name") { value = Name(index), isDelayed = true };
            name.AddToClassList(TextField.alignedFieldUssClassName);
            name.RegisterValueChangedCallback(e =>
            {
                if (!RenameState(index, e.newValue)) name.SetValueWithoutNotify(e.previousValue);
            });
            _detail.Add(name);

            var parents = new List<string> { "" };
            parents.AddRange(Enumerable.Range(0, States.arraySize).Where(i => i != index).Select(Name));
            if (!parents.Contains(Parent(index))) parents.Add(Parent(index));
            var parent = new DropdownField("Parent") { choices = parents };
            parent.AddToClassList(DropdownField.alignedFieldUssClassName);
            parent.formatListItemCallback = parent.formatSelectedValueCallback = p => string.IsNullOrEmpty(p) ? "(root)" : p;
            parent.SetValueWithoutNotify(Parent(index));
            parent.RegisterValueChangedCallback(e => SetParentOf(index, e.newValue));
            _detail.Add(parent);

            foreach (var (field, label) in new[]
            {
                ("randomChildren", "Random child order"), ("completeAll", "Wait for all tasks"),
                ("tasks", "Tasks"), ("enterConditions", "Enter only if"), ("transitions", "Transitions"),
            })
                _detail.Add(new PropertyField(s.FindPropertyRelative(field), label));
            _detail.Bind(serializedObject);
        }

        /// <summary>Why the asset does not cook, or null.</summary>
        public static string Problem(StateMachineAsset asset)
        {
            try
            {
                asset.Cook();
                return null;
            }
            catch (InvalidOperationException e)
            {
                return e.Message;
            }
        }

        void UpdateLive()
        {
            if (_live == null || target == null) return;
            var before = string.Join(",", _counts.Select(c => c.Key + c.Value));
            _counts.Clear();
            int total = 0;
            if (Application.isPlaying && HsmSystem.Handle.IsAttached)
                foreach (var scheduler in HsmScheduler.Live)
                    foreach (ulong id in scheduler.Instances)
                    {
                        if (!HsmSystem.TryGetInfo(new AgesHsmInstance { id = id }, out var info) || info.asset_id != Asset.Id) continue;
                        total++;
                        unsafe
                        {
                            for (int i = 0; i < info.path_len && i < 8; i++)
                            {
                                string state = HsmSystem.StateName(info.asset_id, info.path[i]);
                                _counts.TryGetValue(state, out int n);
                                _counts[state] = n + 1;
                            }
                        }
                    }
            _live.text = total > 0 ? $"{total} instances running." : "";
            _live.style.display = total > 0 ? DisplayStyle.Flex : DisplayStyle.None;
            _apply.style.display = Application.isPlaying && total > 0 ? DisplayStyle.Flex : DisplayStyle.None;
            if (before != string.Join(",", _counts.Select(c => c.Key + c.Value))) _tree.RefreshItems();
        }

        void ApplyToRunning()
        {
            if (Problem(Asset) == null) Asset.Register();
        }
    }
}
