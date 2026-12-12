// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    static class DrawerUtil
    {
        public static PropertyField Add(VisualElement parent, SerializedProperty owner, string name, string label = null)
        {
            var p = owner.FindPropertyRelative(name);
            var field = label == null ? new PropertyField(p) : new PropertyField(p, label);
            field.BindProperty(p);
            parent.Add(field);
            return field;
        }

        public static void Show(VisualElement e, bool shown) => e.style.display = shown ? DisplayStyle.Flex : DisplayStyle.None;

        public static List<string> AttributeNames() =>
            AbilityProject.Find<AttributeSchema>().SelectMany(s => s.attributes).Select(a => a.name)
                .Where(n => !string.IsNullOrEmpty(n)).Distinct().OrderBy(n => n, StringComparer.Ordinal).ToList();

        /// <summary>A tag picker bound to a list of strings.</summary>
        public static Ages.EditorKit.TagField Tags(string label, SerializedProperty list, string root)
        {
            var field = new Ages.EditorKit.TagField(label, true, root);
            var copy = list.Copy();
            void Load()
            {
                var values = new List<string>();
                for (int i = 0; i < copy.arraySize; i++) values.Add(copy.GetArrayElementAtIndex(i).stringValue);
                field.SetValuesWithoutNotify(values);
            }
            Load();
            field.Changed += () =>
            {
                var values = field.Values.ToList();
                copy.arraySize = values.Count;
                for (int i = 0; i < values.Count; i++) copy.GetArrayElementAtIndex(i).stringValue = values[i];
                copy.serializedObject.ApplyModifiedProperties();
            };
            field.TrackPropertyValue(copy, _ => Load());
            return field;
        }

        public static string Root(System.Reflection.FieldInfo field) =>
            (field?.GetCustomAttributes(typeof(TagFilterAttribute), true).FirstOrDefault() as TagFilterAttribute)?.Root;
    }

    [CustomPropertyDrawer(typeof(TagContainer))]
    sealed class TagContainerDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property) =>
            DrawerUtil.Tags(property.displayName, property.FindPropertyRelative("tags"), DrawerUtil.Root(fieldInfo));
    }

    [CustomPropertyDrawer(typeof(Tag))]
    sealed class TagDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var name = property.FindPropertyRelative("name").Copy();
            var field = new Ages.EditorKit.TagField(property.displayName, false, DrawerUtil.Root(fieldInfo));
            field.SetValueWithoutNotify(name.stringValue);
            field.Changed += () =>
            {
                name.stringValue = field.Value;
                name.serializedObject.ApplyModifiedProperties();
            };
            field.TrackPropertyValue(name, p => field.SetValueWithoutNotify(p.stringValue));
            return field;
        }
    }

    [CustomPropertyDrawer(typeof(AttributeNameAttribute))]
    sealed class AttributeNameDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var copy = property.Copy();
            var row = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            var text = new TextField(property.displayName) { style = { flexGrow = 1 } };
            text.AddToClassList(TextField.alignedFieldUssClassName);
            text.BindProperty(copy);
            row.Add(text);
            var pick = new Button { text = "▾", tooltip = "Pick an attribute of the project's schemas" };
            pick.clicked += () =>
            {
                var menu = new GenericDropdownMenu();
                var names = DrawerUtil.AttributeNames();
                if (names.Count == 0) menu.AddDisabledItem("No attribute schema in the project", false);
                foreach (var n in names)
                    menu.AddItem(n, n == copy.stringValue, () =>
                    {
                        copy.stringValue = n;
                        copy.serializedObject.ApplyModifiedProperties();
                    });
                menu.DropDown(pick.worldBound, pick, DropdownMenuSizeMode.Auto);
            };
            row.Add(pick);
            return row;
        }
    }

    [CustomPropertyDrawer(typeof(Scalable))]
    sealed class ScalableDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var root = new VisualElement();
            var line = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            var value = property.FindPropertyRelative("value");
            var table = property.FindPropertyRelative("table").Copy();
            var rowName = property.FindPropertyRelative("row").Copy();

            var number = new FloatField(property.displayName) { style = { flexGrow = 1 } };
            number.AddToClassList(FloatField.alignedFieldUssClassName);
            number.BindProperty(value);
            line.Add(number);
            var toggle = new Button { text = "∿", tooltip = "Scale by a curve over level" };
            line.Add(toggle);
            root.Add(line);

            var curve = new VisualElement { style = { marginLeft = 15 } };
            DrawerUtil.Add(curve, property, "table", "× curve table");
            var choose = new Button { tooltip = "Curve row" };
            curve.Add(choose);
            root.Add(curve);

            void Refresh()
            {
                var t = table.objectReferenceValue as CurveTable;
                choose.text = string.IsNullOrEmpty(rowName.stringValue) ? "Pick a row…" : "Row: " + rowName.stringValue;
                DrawerUtil.Show(choose, t != null);
            }

            bool open = table.objectReferenceValue != null || !string.IsNullOrEmpty(rowName.stringValue);
            DrawerUtil.Show(curve, open);
            toggle.clicked += () => DrawerUtil.Show(curve, open = !open);
            choose.clicked += () =>
            {
                var t = table.objectReferenceValue as CurveTable;
                if (t == null) return;
                var menu = new GenericDropdownMenu();
                foreach (var r in new[] { "" }.Concat(t.rows.Select(r => r.name)))
                    menu.AddItem(r.Length == 0 ? "None" : r, r == rowName.stringValue, () =>
                    {
                        rowName.stringValue = r;
                        rowName.serializedObject.ApplyModifiedProperties();
                        Refresh();
                    });
                menu.DropDown(choose.worldBound, choose, DropdownMenuSizeMode.Auto);
            };
            root.TrackPropertyValue(table, _ => Refresh());
            root.TrackPropertyValue(rowName, _ => Refresh());
            Refresh();
            return root;
        }
    }

    [CustomPropertyDrawer(typeof(Magnitude))]
    sealed class MagnitudeDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var root = new VisualElement();
            var kind = property.FindPropertyRelative("kind").Copy();
            DrawerUtil.Add(root, property, "kind", property.displayName);
            var body = new VisualElement { style = { marginLeft = 15 } };
            root.Add(body);

            var scalable = new VisualElement();
            DrawerUtil.Add(scalable, property, "value");
            var based = new VisualElement();
            foreach (var name in new[] { "attribute", "captureSource", "snapshot", "attributeCalc", "finalChannel" })
                DrawerUtil.Add(based, property, name);
            var more = new Foldout { text = "Filters and lookup curve", value = false };
            foreach (var name in new[] { "sourceTagFilter", "targetTagFilter", "lookupTable", "lookupRow" })
                DrawerUtil.Add(more, property, name);
            based.Add(more);
            var custom = new VisualElement();
            DrawerUtil.Add(custom, property, "formula");
            var caller = new VisualElement();
            DrawerUtil.Add(caller, property, "setByCallerTag", "Tag");
            var factors = new VisualElement();
            foreach (var name in new[] { "coefficient", "preAdd", "postAdd" })
                DrawerUtil.Add(factors, property, name);

            body.Add(scalable);
            body.Add(based);
            body.Add(custom);
            body.Add(caller);
            body.Add(factors);

            void Refresh(SerializedProperty p)
            {
                var k = (MagnitudeKind)p.intValue;
                DrawerUtil.Show(scalable, k == MagnitudeKind.Scalable);
                DrawerUtil.Show(based, k == MagnitudeKind.AttributeBased);
                DrawerUtil.Show(custom, k == MagnitudeKind.Custom);
                DrawerUtil.Show(caller, k == MagnitudeKind.SetByCaller);
                DrawerUtil.Show(factors, k == MagnitudeKind.AttributeBased || k == MagnitudeKind.Custom);
            }
            Refresh(kind);
            root.TrackPropertyValue(kind, Refresh);
            return root;
        }
    }

    [CustomPropertyDrawer(typeof(ModifierDef))]
    sealed class ModifierDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var card = new AgesCard();
            DrawerUtil.Add(card, property, "attribute");
            DrawerUtil.Add(card, property, "op", "Operation");
            DrawerUtil.Add(card, property, "magnitude");
            var more = new Foldout { text = "Channel and tag conditions", value = false };
            DrawerUtil.Add(more, property, "channel");
            DrawerUtil.Add(more, property, "sourceTags");
            DrawerUtil.Add(more, property, "targetTags");
            card.Add(more);
            return card;
        }
    }
}
