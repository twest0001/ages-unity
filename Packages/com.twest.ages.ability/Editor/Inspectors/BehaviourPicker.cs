// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    /// <summary>Chooses the ability's script type and shows its settings.</summary>
    sealed class BehaviourPicker : VisualElement
    {
        const string None = "None (the asset does everything)";

        public BehaviourPicker(SerializedProperty property)
        {
            var copy = property.Copy();
            var types = TypeCache.GetTypesDerivedFrom<AbilityBehaviour>()
                .Where(t => !t.IsAbstract && !t.IsGenericType && t.IsDefined(typeof(SerializableAttribute), false))
                .OrderBy(t => t.Name, StringComparer.Ordinal).ToList();
            var names = new List<string> { None };
            names.AddRange(types.Select(t => ObjectNames.NicifyVariableName(t.Name)));
            var current = copy.managedReferenceValue?.GetType();
            var choose = new DropdownField("Script", names, Math.Max(0, types.IndexOf(current) + 1));
            choose.AddToClassList(DropdownField.alignedFieldUssClassName);
            Add(choose);
            var settings = new VisualElement();
            Add(settings);

            void Show()
            {
                settings.Clear();
                var value = copy.managedReferenceValue;
                if (value == null) return;
                var it = copy.Copy();
                var end = it.GetEndProperty();
                bool enter = true;
                while (it.NextVisible(enter) && !SerializedProperty.EqualContents(it, end))
                {
                    enter = false;
                    var field = new PropertyField(it.Copy());
                    field.BindProperty(it.Copy());
                    settings.Add(field);
                }
            }

            choose.RegisterValueChangedCallback(_ =>
            {
                int i = choose.index - 1;
                copy.managedReferenceValue = i < 0 ? null : Activator.CreateInstance(types[i]);
                copy.serializedObject.ApplyModifiedProperties();
                Show();
            });
            Show();
        }
    }
}
