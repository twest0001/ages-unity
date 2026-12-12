// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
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

    /// <summary>[AgesFlags] on a [Flags] enum field: a titled set of toggles, one per named flag.</summary>
    [CustomPropertyDrawer(typeof(AgesFlagsAttribute))]
    public sealed class AgesFlagsDrawer : PropertyDrawer
    {
        /// <summary>One toggle row of a flags enum: the bit, its label and its tooltip.</summary>
        public readonly struct Entry
        {
            public readonly long Bit;
            public readonly string Label, Tooltip;
            public Entry(long bit, string label, string tooltip) { Bit = bit; Label = label; Tooltip = tooltip; }
        }

        /// <summary>The single-bit named members of an enum (combined masks and zero are skipped).</summary>
        public static List<Entry> Entries(Type enumType)
        {
            var list = new List<Entry>();
            foreach (var f in enumType.GetFields(BindingFlags.Static | BindingFlags.Public))
            {
                long v = Convert.ToInt64(f.GetRawConstantValue());
                if (v == 0 || (v & (v - 1)) != 0) continue;
                var name = f.GetCustomAttribute<InspectorNameAttribute>()?.displayName ?? ObjectNames.NicifyVariableName(f.Name);
                list.Add(new Entry(v, name, f.GetCustomAttribute<TooltipAttribute>()?.tooltip ?? ""));
            }
            return list;
        }

        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            if (property.propertyType != SerializedPropertyType.Enum || fieldInfo == null || !fieldInfo.FieldType.IsEnum)
                return new HelpBox($"{property.displayName}: [AgesFlags] works only on enum fields.", HelpBoxMessageType.Warning);
            var entries = Entries(fieldInfo.FieldType);
            var path = property.propertyPath;
            var so = property.serializedObject;

            var root = new VisualElement { tooltip = property.tooltip };
            root.AddToClassList("ages-flags");
            var head = new VisualElement();
            head.style.flexDirection = FlexDirection.Row;
            var title = new Label(property.displayName) { tooltip = property.tooltip };
            title.style.flexGrow = 1;
            title.style.unityFontStyleAndWeight = FontStyle.Bold;
            head.Add(title);
            var all = new Button { text = "All", tooltip = "Turn every option on" };
            var none = new Button { text = "None", tooltip = "Turn every option off" };
            head.Add(all);
            head.Add(none);
            root.Add(head);

            var toggles = new List<(Entry entry, Toggle toggle)>();
            foreach (var e in entries)
            {
                var entry = e;
                var t = new Toggle(entry.Label) { tooltip = entry.Tooltip };
                t.style.marginLeft = 12;
                t.RegisterValueChangedCallback(ev => Write(so, path, p => p.intValue = ev.newValue ? p.intValue | (int)entry.Bit : p.intValue & ~(int)entry.Bit));
                toggles.Add((entry, t));
                root.Add(t);
            }
            int mask = 0;
            foreach (var e in entries) mask |= (int)e.Bit;
            all.clicked += () => Write(so, path, p => p.intValue |= mask);
            none.clicked += () => Write(so, path, p => p.intValue &= ~mask);

            void Pull()
            {
                foreach (var (entry, toggle) in toggles)
                {
                    int on = 0, off = 0;
                    foreach (var target in so.targetObjects)
                    {
                        using var other = new SerializedObject(target);
                        var p = other.FindProperty(path);
                        if (p == null) continue;
                        if ((p.intValue & (int)entry.Bit) != 0) on++; else off++;
                    }
                    toggle.showMixedValue = on > 0 && off > 0;
                    toggle.SetValueWithoutNotify(on > 0 && off == 0);
                }
            }
            Pull();
            root.TrackPropertyValue(property, _ => Pull());
            return root;
        }

        static void Write(SerializedObject so, string path, Action<SerializedProperty> change)
        {
            foreach (var target in so.targetObjects)
            {
                using var other = new SerializedObject(target);
                var p = other.FindProperty(path);
                if (p == null) continue;
                change(p);
                other.ApplyModifiedProperties();
            }
            so.Update();
        }

        // IMGUI inspectors (rare in 6000.x): Unity's own flags popup.
        public override void OnGUI(Rect position, SerializedProperty property, GUIContent label) =>
            EditorGUI.PropertyField(position, property, label);
    }
}
