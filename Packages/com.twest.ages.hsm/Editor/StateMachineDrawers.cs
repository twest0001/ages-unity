// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;

namespace Ages.Hsm.EditorTools
{
    /// <summary>Pickers for the names a state machine refers to by string.</summary>
    static class Names
    {
        public static IEnumerable<string> Of(SerializedObject asset, string array) =>
            Enumerable.Range(0, asset.FindProperty(array).arraySize)
                .Select(i => asset.FindProperty(array).GetArrayElementAtIndex(i).FindPropertyRelative("name").stringValue)
                .Where(n => !string.IsNullOrEmpty(n));

        /// <summary>A dropdown bound to a string property; unknown values stay visible and are marked.</summary>
        public static DropdownField Dropdown(string label, SerializedProperty property, System.Func<IEnumerable<string>> choices)
        {
            var field = new DropdownField(label) { choices = choices().ToList() };
            field.AddToClassList(BaseField<string>.alignedFieldUssClassName);
            void Show(SerializedProperty p)
            {
                var list = choices().ToList();
                if (!string.IsNullOrEmpty(p.stringValue) && !list.Contains(p.stringValue)) list.Add(p.stringValue);
                field.choices = list;
                field.SetValueWithoutNotify(p.stringValue);
            }
            Show(property);
            field.TrackPropertyValue(property, Show);
            field.RegisterCallback<PointerDownEvent>(_ => Show(property), TrickleDown.TrickleDown);
            field.RegisterValueChangedCallback(e =>
            {
                property.stringValue = e.newValue;
                property.serializedObject.ApplyModifiedProperties();
            });
            return field;
        }
    }

    [CustomPropertyDrawer(typeof(StateMachineAsset.Condition))]
    public sealed class ConditionDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var asset = property.serializedObject;
            var box = new VisualElement();
            box.Add(Names.Dropdown("Parameter", property.FindPropertyRelative("parameter"), () => Names.Of(asset, "parameters")));
            box.Add(new PropertyField(property.FindPropertyRelative("op"), "Is"));
            box.Add(new PropertyField(property.FindPropertyRelative("value")));
            box.Bind(asset);
            return box;
        }
    }

    [CustomPropertyDrawer(typeof(StateMachineAsset.Task))]
    public sealed class TaskDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var box = new VisualElement();
            box.Add(new PropertyField(property.FindPropertyRelative("kind"), "Task kind"));
            box.Add(new PropertyField(property.FindPropertyRelative("parameters"), "Parameters (consecutive)"));
            box.Bind(property.serializedObject);
            return box;
        }
    }

    [CustomPropertyDrawer(typeof(StateMachineAsset.Transition))]
    public sealed class TransitionDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var asset = property.serializedObject;
            var trigger = property.FindPropertyRelative("trigger");
            var targetKind = property.FindPropertyRelative("targetKind");

            var box = new VisualElement();
            box.Add(new PropertyField(trigger, "On"));
            var eventName = new PropertyField(property.FindPropertyRelative("eventName"), "Event");
            var seconds = new PropertyField(property.FindPropertyRelative("seconds"), "After (s)");
            box.Add(eventName);
            box.Add(seconds);
            box.Add(new PropertyField(targetKind, "Go to"));
            var target = Names.Dropdown("State", property.FindPropertyRelative("target"), () => Names.Of(asset, "states"));
            box.Add(target);
            box.Add(new PropertyField(property.FindPropertyRelative("priority")));
            box.Add(new PropertyField(property.FindPropertyRelative("conditions"), "Only if"));

            void Show()
            {
                eventName.style.display = trigger.enumValueIndex == (int)TransitionTrigger.Event ? DisplayStyle.Flex : DisplayStyle.None;
                seconds.style.display = trigger.enumValueIndex == (int)TransitionTrigger.Timeout ? DisplayStyle.Flex : DisplayStyle.None;
                target.style.display = targetKind.enumValueIndex == (int)TargetKind.State ? DisplayStyle.Flex : DisplayStyle.None;
            }
            box.TrackPropertyValue(trigger, _ => Show());
            box.TrackPropertyValue(targetKind, _ => Show());
            Show();
            box.Bind(asset);
            return box;
        }
    }
}
