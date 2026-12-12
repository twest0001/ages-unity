// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// A [SerializeReference] list of polymorphic settings (solver stacks, op stacks,
    /// behaviours): "+" opens a searchable list of concrete types; each element is a card
    /// with its type name and a menu (move, duplicate, remove). Edits record Undo.
    /// </summary>
    public sealed class ManagedReferenceList : VisualElement
    {
        readonly SerializedProperty _array;
        readonly Type _baseType;
        readonly string _title;
        readonly VisualElement _items = new VisualElement();
        int _lastSize = -1;

        public ManagedReferenceList(SerializedProperty arrayProperty, Type baseType, string title = null)
        {
            _array = arrayProperty;
            _baseType = baseType;
            _title = title ?? arrayProperty.displayName;
            AddToClassList("ages-reflist");

            var header = new VisualElement();
            header.AddToClassList("ages-row");
            var t = new Label(_title);
            t.AddToClassList("ages-bold");
            t.AddToClassList("ages-grow");
            header.Add(t);
            var add = new Button { text = "+", tooltip = $"Add a {ObjectNames.NicifyVariableName(baseType.Name)}" };
            add.clicked += () => OpenAdd(add);
            add.AddToClassList("ages-icon-button");
            header.Add(add);
            Add(header);
            Add(_items);

            if (_array.serializedObject.isEditingMultipleObjects)
            {
                Add(new HelpBox("Select a single object to edit this list.", HelpBoxMessageType.Info));
                add.SetEnabled(false);
            }
            Rebuild();
            this.TrackPropertyValue(_array, _ => { if (_array.arraySize != _lastSize) Rebuild(); });
        }

        void Rebuild()
        {
            _items.Clear();
            _array.serializedObject.Update();
            _lastSize = _array.arraySize;
            if (_lastSize == 0)
            {
                var empty = new Label("Empty. Press + to add one.");
                empty.AddToClassList("ages-muted");
                _items.Add(empty);
            }
            for (int i = 0; i < _lastSize; i++) _items.Add(Item(i));
        }

        VisualElement Item(int index)
        {
            var element = _array.GetArrayElementAtIndex(index);
            var card = new AgesCard();
            card.AddToClassList("ages-reflist__item");
            var header = new VisualElement();
            header.AddToClassList("ages-reflist__header");
            var value = element.managedReferenceValue;
            var name = new Label(value == null ? "(missing type)" : ObjectNames.NicifyVariableName(value.GetType().Name));
            name.AddToClassList("ages-reflist__type");
            header.Add(name);
            var menu = new Button { text = "⋮", tooltip = "Move, duplicate or remove" };
            menu.AddToClassList("ages-icon-button");
            menu.clicked += () => ItemMenu(index, menu);
            header.Add(menu);
            card.Add(header);
            if (value != null)
            {
                var field = new PropertyField(element, "") { };
                field.BindProperty(element);
                card.Add(field);
            }
            return card;
        }

        void ItemMenu(int index, VisualElement anchor)
        {
            var m = new GenericMenu();
            if (index > 0) m.AddItem(new GUIContent("Move up"), false, () => Edit("Move Item", () => _array.MoveArrayElement(index, index - 1)));
            else m.AddDisabledItem(new GUIContent("Move up"));
            if (index < _array.arraySize - 1) m.AddItem(new GUIContent("Move down"), false, () => Edit("Move Item", () => _array.MoveArrayElement(index, index + 1)));
            else m.AddDisabledItem(new GUIContent("Move down"));
            m.AddItem(new GUIContent("Duplicate"), false, () => Edit("Duplicate Item", () =>
            {
                var source = _array.GetArrayElementAtIndex(index).managedReferenceValue;
                _array.InsertArrayElementAtIndex(index + 1);
                _array.GetArrayElementAtIndex(index + 1).managedReferenceValue =
                    source == null ? null : JsonUtility.FromJson(JsonUtility.ToJson(source), source.GetType());
            }));
            m.AddSeparator("");
            m.AddItem(new GUIContent("Remove"), false, () => Edit("Remove Item", () => _array.DeleteArrayElementAtIndex(index)));
            m.DropDown(anchor.worldBound);
        }

        void OpenAdd(VisualElement anchor)
        {
            var types = TypeCache.GetTypesDerivedFrom(_baseType).Append(_baseType)
                .Where(t => !t.IsAbstract && !t.IsGenericType && !t.IsInterface && t.IsSerializable &&
                            !typeof(UnityEngine.Object).IsAssignableFrom(t) && t.GetConstructor(Type.EmptyTypes) != null)
                .Distinct()
                .OrderBy(t => t.Name);
            var entries = types.Select(t => new AgesDropdown.Entry { Path = ObjectNames.NicifyVariableName(t.Name), Payload = t });
            AgesDropdown.Show(anchor, _title, entries, o => Edit("Add Item", () =>
            {
                int i = _array.arraySize;
                _array.arraySize = i + 1;
                _array.GetArrayElementAtIndex(i).managedReferenceValue = Activator.CreateInstance((Type)o);
            }));
        }

        void Edit(string undoName, Action change)
        {
            _array.serializedObject.Update();
            change();
            _array.serializedObject.ApplyModifiedProperties();
            Undo.SetCurrentGroupName(undoName);
            Rebuild();
        }
    }
}
