// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor.IMGUI.Controls;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Searchable tree dropdown (Unity's AdvancedDropdown, the Add Component look) over
    /// "Folder/Sub/Item" paths. A path that is also a folder gets a selectable first child.
    /// </summary>
    public sealed class AgesDropdown : AdvancedDropdown
    {
        public struct Entry
        {
            public string Path;
            public object Payload;
            public bool Checked;
        }

        readonly string _title;
        readonly List<Entry> _entries;
        readonly Action<object> _picked;

        public AgesDropdown(string title, IEnumerable<Entry> entries, Action<object> picked) : base(new AdvancedDropdownState())
        {
            _title = title;
            _entries = new List<Entry>(entries);
            _picked = picked;
            minimumSize = new Vector2(280, 320);
        }

        /// <summary>Opens below <paramref name="anchor"/>.</summary>
        public static void Show(VisualElement anchor, string title, IEnumerable<Entry> entries, Action<object> picked) =>
            new AgesDropdown(title, entries, picked).Show(anchor.worldBound);

        protected override AdvancedDropdownItem BuildRoot()
        {
            var root = new AdvancedDropdownItem(_title);
            var folders = new Dictionary<string, AdvancedDropdownItem>();
            var leaves = new Dictionary<string, AdvancedDropdownItem>();
            for (int i = 0; i < _entries.Count; i++)
            {
                string[] parts = _entries[i].Path.Split('/');
                var parent = root;
                string prefix = "";
                for (int p = 0; p < parts.Length - 1; p++)
                {
                    prefix = prefix.Length == 0 ? parts[p] : prefix + "/" + parts[p];
                    if (!folders.TryGetValue(prefix, out var folder))
                    {
                        folder = new AdvancedDropdownItem(parts[p]) { id = -1 };
                        parent.AddChild(folder);
                        folders[prefix] = folder;
                    }
                    parent = folder;
                }
                var leaf = new AdvancedDropdownItem((_entries[i].Checked ? "✓ " : "") + parts[parts.Length - 1]) { id = i };
                parent.AddChild(leaf);
                leaves[_entries[i].Path] = leaf;
            }
            // An entry that is also a folder ("A.B" with children "A.B.C"): put a selectable copy inside the folder.
            foreach (var kv in folders)
                if (leaves.TryGetValue(kv.Key, out var self))
                    kv.Value.AddChild(new AdvancedDropdownItem(self.name) { id = self.id });
            return root;
        }

        protected override void ItemSelected(AdvancedDropdownItem item)
        {
            if (item.id >= 0 && item.id < _entries.Count) _picked(_entries[item.id].Payload);
        }
    }
}
