// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Reflection;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>[AgesTag] on a string field (or each element of a string list).</summary>
    [CustomPropertyDrawer(typeof(AgesTagAttribute))]
    public sealed class AgesTagDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            if (property.propertyType != SerializedPropertyType.String)
                return new HelpBox($"{property.displayName}: [AgesTag] works only on string fields.", HelpBoxMessageType.Warning);
            var field = new TagField(property.displayName, false, ((AgesTagAttribute)attribute).Root) { tooltip = property.tooltip };
            void Pull()
            {
                field.SetValueWithoutNotify(property.stringValue);
                field.ShowMixed(property.hasMultipleDifferentValues);
            }
            Pull();
            field.TrackPropertyValue(property, _ => Pull());
            field.Changed += () =>
            {
                property.stringValue = field.Value;
                property.serializedObject.ApplyModifiedProperties();
            };
            return field;
        }

        // IMGUI inspectors (rare in 6000.x): a plain text field.
        public override void OnGUI(Rect position, SerializedProperty property, GUIContent label) =>
            EditorGUI.PropertyField(position, property, label);
    }

    /// <summary>[AgesUnit("m")] on a number or vector field: the value with a unit suffix.</summary>
    [CustomPropertyDrawer(typeof(AgesUnitAttribute))]
    public sealed class AgesUnitDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            VisualElement field;
            string label = property.displayName;
            var range = fieldInfo?.GetCustomAttribute<RangeAttribute>();
            var min = fieldInfo?.GetCustomAttribute<MinAttribute>();
            switch (property.propertyType)
            {
                case SerializedPropertyType.Float when range != null:
                    field = Bound(new Slider(label, range.min, range.max) { showInputField = true }, property);
                    break;
                case SerializedPropertyType.Integer when range != null:
                    field = Bound(new SliderInt(label, (int)range.min, (int)range.max) { showInputField = true }, property);
                    break;
                case SerializedPropertyType.Float:
                    var f = new FloatField(label);
                    if (min != null) f.RegisterValueChangedCallback(e => { if (e.newValue < min.min) f.value = min.min; });
                    field = Bound(f, property);
                    break;
                case SerializedPropertyType.Integer:
                    var i = new IntegerField(label);
                    if (min != null) i.RegisterValueChangedCallback(e => { if (e.newValue < min.min) i.value = (int)min.min; });
                    field = Bound(i, property);
                    break;
                case SerializedPropertyType.Vector2: field = Bound(new Vector2Field(label), property); break;
                case SerializedPropertyType.Vector3: field = Bound(new Vector3Field(label), property); break;
                case SerializedPropertyType.Vector4: field = Bound(new Vector4Field(label), property); break;
                case SerializedPropertyType.Vector2Int: field = Bound(new Vector2IntField(label), property); break;
                case SerializedPropertyType.Vector3Int: field = Bound(new Vector3IntField(label), property); break;
                default:
                    return new HelpBox($"{label}: [AgesUnit] works only on number and vector fields.", HelpBoxMessageType.Warning);
            }
            field.tooltip = property.tooltip;
            field.AddToClassList("unity-base-field__aligned");
            var unit = new Label(((AgesUnitAttribute)attribute).Unit);
            unit.AddToClassList("ages-muted");
            unit.style.marginLeft = 3;
            unit.style.unityTextAlign = TextAnchor.MiddleLeft;
            field.Add(unit);
            return field;
        }

        static VisualElement Bound<T>(T field, SerializedProperty property) where T : VisualElement, IBindable
        {
            field.BindProperty(property);
            return field;
        }

        public override float GetPropertyHeight(SerializedProperty property, GUIContent label) =>
            EditorGUI.GetPropertyHeight(property.propertyType, label);

        public override void OnGUI(Rect position, SerializedProperty property, GUIContent label)
        {
            label = new GUIContent($"{label.text} ({((AgesUnitAttribute)attribute).Unit})", label.tooltip);
            var range = fieldInfo?.GetCustomAttribute<RangeAttribute>();
            if (range != null && property.propertyType == SerializedPropertyType.Float)
                EditorGUI.Slider(position, property, range.min, range.max, label);
            else if (range != null && property.propertyType == SerializedPropertyType.Integer)
                EditorGUI.IntSlider(position, property, (int)range.min, (int)range.max, label);
            else
                EditorGUI.PropertyField(position, property, label);
        }
    }
}
