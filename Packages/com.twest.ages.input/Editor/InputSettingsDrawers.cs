// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.Utilities;
using UnityEngine.UIElements;

namespace Ages.InputMapping.EditorTools
{
    /// <summary>
    /// A modifier or trigger list element: pick the type, edit its fields. Unity's own
    /// list adds empty managed references, so the picker is how an element gets a type.
    /// </summary>
    abstract class InputSettingsDrawer : PropertyDrawer
    {
        protected abstract Type BaseType { get; }

        static string Title(Type t) => ObjectNames.NicifyVariableName(
            t.Name.Replace("Modifier", "").Replace("Trigger", ""));

        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var root = new VisualElement();
            var copy = property.Copy();
            Build(root, copy);
            return root;
        }

        void Build(VisualElement root, SerializedProperty property)
        {
            root.Clear();
            var current = property.managedReferenceValue?.GetType();
            var menu = new ToolbarMenu { text = current == null ? "Choose a type…" : Title(current) };
            foreach (var type in TypeCache.GetTypesDerivedFrom(BaseType).Where(t => !t.IsAbstract).OrderBy(t => t.Name))
            {
                var t = type;
                menu.menu.AppendAction(Title(t), _ =>
                {
                    property.managedReferenceValue = Activator.CreateInstance(t);
                    property.serializedObject.ApplyModifiedProperties();
                    Build(root, property);
                });
            }
            root.Add(menu);
            if (current == null) return;

            var child = property.Copy();
            var end = property.GetEndProperty();
            bool enter = true;
            while (child.NextVisible(enter) && !SerializedProperty.EqualContents(child, end))
            {
                enter = false;
                var field = new PropertyField(child.Copy());
                field.Bind(property.serializedObject);
                root.Add(field);
            }
        }
    }

    [CustomPropertyDrawer(typeof(InputModifierSettings), true)]
    sealed class InputModifierDrawer : InputSettingsDrawer
    {
        protected override Type BaseType => typeof(InputModifierSettings);
    }

    [CustomPropertyDrawer(typeof(InputTriggerSettings), true)]
    sealed class InputTriggerDrawer : InputSettingsDrawer
    {
        protected override Type BaseType => typeof(InputTriggerSettings);
    }

    /// <summary>A key path field with a searchable list of the catalogue.</summary>
    static class InputKeyPicker
    {
        /// <summary>The catalogue path of a control, or null if the catalogue has none.</summary>
        public static string PathOf(InputControl control)
        {
            var device = control.device;
            string kind = device is Keyboard ? "keyboard" : device is Mouse ? "mouse" : device is Gamepad ? "gamepad" :
                device is Joystick ? "joystick" : device is Touchscreen ? "touchscreen" : null;
            if (kind == null || control.path.Length <= device.path.Length) return null;
            string path = kind + control.path.Substring(device.path.Length);
            return InputKeys.TryGet(InputKeys.Id(path), out _) ? path : null;
        }

        public static void Show(Rect at, Action<string> picked)
        {
            var menu = new GenericMenu();
            menu.AddItem(new GUIContent("Unbound"), false, () => picked(""));
            menu.AddItem(new GUIContent("Any key"), false, () => picked(InputKeys.Any));
            foreach (var k in InputKeys.All)
            {
                var path = k.Path;
                menu.AddItem(new GUIContent(path), false, () => picked(path));
            }
            menu.DropDown(at);
        }
    }

    [CustomPropertyDrawer(typeof(InputKeyMapping))]
    sealed class InputKeyMappingDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var root = new VisualElement();
            root.Add(new PropertyField(property.FindPropertyRelative("action")));
            var key = property.FindPropertyRelative("key").Copy();
            var row = new VisualElement();
            row.style.flexDirection = FlexDirection.Row;
            var field = new TextField("Key") { bindingPath = key.propertyPath };
            field.style.flexGrow = 1;
            field.AddToClassList(TextField.alignedFieldUssClassName);
            var pick = new Button { text = "…", tooltip = "Pick a key" };
            pick.clicked += () => InputKeyPicker.Show(pick.worldBound, path =>
            {
                key.stringValue = path;
                key.serializedObject.ApplyModifiedProperties();
            });
            var listen = new Button { text = "Listen", tooltip = "Press a button on the device to bind" };
            listen.clicked += () =>
            {
                listen.text = "Press…";
                InputSystem.onAnyButtonPress.CallOnce(control =>
                {
                    listen.text = "Listen";
                    var path = InputKeyPicker.PathOf(control);
                    if (path == null) return;
                    key.stringValue = path;
                    key.serializedObject.ApplyModifiedProperties();
                });
            };
            row.Add(field);
            row.Add(listen);
            row.Add(pick);
            root.Add(row);
            root.Add(new PropertyField(property.FindPropertyRelative("mappableName")));
            root.Add(new PropertyField(property.FindPropertyRelative("modifiers")));
            root.Add(new PropertyField(property.FindPropertyRelative("triggers")));
            return root;
        }
    }
}
