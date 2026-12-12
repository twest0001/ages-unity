// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Marks a static parameterless method as a ready-made preset: one click adds a configured
    /// setup to the open scene (with Undo) or applies settings to the scene's component.
    /// Presets are listed in the AGES Hub and in each system's window or inspector
    /// (<see cref="AgesPresetBar"/>); each also has a menu item GameObject > AGES > System > Preset.
    /// </summary>
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class AgesPresetAttribute : Attribute
    {
        /// <summary>Package that owns the preset, e.g. "com.twest.ages.pcg".</summary>
        public readonly string Package;
        /// <summary>System name as in the menu, e.g. "Procedural Graph".</summary>
        public readonly string System;
        /// <summary>Preset name, e.g. "Forest scatter".</summary>
        public readonly string Name;
        /// <summary>Tooltip: what the preset builds.</summary>
        public string Description;
        /// <summary>Lower comes first.</summary>
        public int Order;

        public AgesPresetAttribute(string package, string system, string name)
        {
            Package = package;
            System = system;
            Name = name;
        }
    }

    /// <summary>Finds and runs <see cref="AgesPresetAttribute"/> methods.</summary>
    public static class AgesPresets
    {
        public sealed class Entry
        {
            public string Package, System, Name, Description;
            public int Order;
            public MethodInfo Method;
            public string Menu => $"GameObject/AGES/{System}/{Name}";
        }

        /// <summary>Every preset, ordered by system, then order, then name.</summary>
        public static List<Entry> All()
        {
            var list = new List<Entry>();
            foreach (var m in TypeCache.GetMethodsWithAttribute<AgesPresetAttribute>())
            {
                if (!m.IsStatic || m.GetParameters().Length != 0) continue;
                var a = m.GetCustomAttribute<AgesPresetAttribute>();
                list.Add(new Entry { Package = a.Package, System = a.System, Name = a.Name, Description = a.Description, Order = a.Order, Method = m });
            }
            return list.OrderBy(e => e.System, StringComparer.Ordinal).ThenBy(e => e.Order).ThenBy(e => e.Name, StringComparer.Ordinal).ToList();
        }

        public static List<Entry> For(string package) => All().Where(e => e.Package == package).ToList();

        /// <summary>Runs a preset as one Undo step. Errors are logged, not thrown.</summary>
        public static bool Apply(Entry entry)
        {
            int group = Undo.GetCurrentGroup();
            Undo.SetCurrentGroupName("Add " + entry.Name);
            try
            {
                entry.Method.Invoke(null, null);
                Undo.CollapseUndoOperations(group);
                return true;
            }
            catch (Exception e)
            {
                Debug.LogException(e is TargetInvocationException t && t.InnerException != null ? t.InnerException : e);
                return false;
            }
        }
    }

    /// <summary>A "Presets" dropdown and an Add to scene button for the presets of one package.</summary>
    public sealed class AgesPresetBar : VisualElement
    {
        readonly List<AgesPresets.Entry> _entries;
        readonly DropdownField _dropdown;

        public AgesPresetBar(string package)
        {
            AddToClassList("ages-row");
            _entries = AgesPresets.For(package);
            style.display = _entries.Count == 0 ? DisplayStyle.None : DisplayStyle.Flex;
            _dropdown = new DropdownField("Presets", _entries.Select(e => e.Name).ToList(), 0)
            {
                tooltip = "Ready-made setups. Add to scene builds the chosen one in the open scene; Undo removes it.",
            };
            _dropdown.style.flexGrow = 1;
            Add(_dropdown);
            Add(new Button(AddSelected) { text = "Add to scene", tooltip = "Adds the chosen preset to the open scene (one Undo step)." });
        }

        public int Count => _entries.Count;

        void AddSelected()
        {
            if (_dropdown.index >= 0 && _dropdown.index < _entries.Count) AgesPresets.Apply(_entries[_dropdown.index]);
        }
    }
}
