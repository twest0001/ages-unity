// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Reflection;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Envq.EditorTools
{
    // A query value on one row: the number or toggle, its unit, and the name of
    // the run parameter that replaces it.
    static class ValueRow
    {
        public static VisualElement Build(SerializedProperty property, FieldInfo field, BindableElement value)
        {
            var row = new VisualElement();
            row.style.flexDirection = FlexDirection.Row;
            value.bindingPath = property.FindPropertyRelative("value").propertyPath;
            value.style.flexGrow = 1;
            value.tooltip = property.tooltip;
            value.AddToClassList("unity-base-field__aligned");
            row.Add(value);
            var unit = field?.GetCustomAttribute<EnvqUnitAttribute>();
            if (unit != null)
            {
                var label = new Label(unit.Unit);
                label.style.unityTextAlign = TextAnchor.MiddleLeft;
                label.style.marginLeft = 3;
                row.Add(label);
            }
            var param = new TextField { bindingPath = property.FindPropertyRelative("param").propertyPath };
            param.style.width = 90;
            param.tooltip = "Run parameter that replaces this value. Empty: the value is fixed.";
            param.textEdition.placeholder = "parameter";
            row.Add(param);
            row.Bind(property.serializedObject);
            return row;
        }
    }

    [CustomPropertyDrawer(typeof(EnvqFloat))]
    sealed class EnvqFloatDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property) =>
            ValueRow.Build(property, fieldInfo, new FloatField(property.displayName));
    }

    [CustomPropertyDrawer(typeof(EnvqBool))]
    sealed class EnvqBoolDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property) =>
            ValueRow.Build(property, fieldInfo, new Toggle(property.displayName));
    }
}
