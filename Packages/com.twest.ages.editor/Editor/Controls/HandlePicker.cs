// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    public struct HandleItem
    {
        /// <summary>The native handle id (ages handles are 64-bit, 0 = null).</summary>
        public ulong Id;
        /// <summary>Shown in the dropdown; "/" groups ("World 1/Agent 17").</summary>
        public string Path;
    }

    /// <summary>A system's live objects, for HandlePicker. Implemented by each system's editor.</summary>
    public interface IHandleSource
    {
        string Title { get; }
        IEnumerable<HandleItem> Items();
        /// <summary>The handle behind a selected GameObject, if it has one.</summary>
        bool TryFromGameObject(GameObject go, out ulong id);
    }

    /// <summary>
    /// Picks a live native object: a searchable list from an IHandleSource, or follow the
    /// Hierarchy selection (on by default; the pin button stops following).
    /// </summary>
    public sealed class HandlePicker : VisualElement
    {
        readonly IHandleSource _source;
        readonly Button _button;
        readonly ToolbarToggleButton _follow;
        ulong _value;
        string _label = "None";

        public event Action<ulong> Changed;
        public ulong Value => _value;
        public bool FollowSelection { get => _follow.Value; set => _follow.Value = value; }

        public HandlePicker(string label, IHandleSource source)
        {
            _source = source;
            AddToClassList("ages-row");
            AddToClassList("ages-handle-picker");
            if (!string.IsNullOrEmpty(label))
            {
                var l = new Label(label);
                l.style.minWidth = 80;
                Add(l);
            }
            _button = new Button(Open) { text = "None ▾", tooltip = $"Pick a live {source.Title}" };
            _button.AddToClassList("ages-grow");
            Add(_button);
            _follow = new ToolbarToggleButton("Follow selection", true, "Follow the Hierarchy selection (unpin to keep this target)");
            _follow.Changed += on => { if (on) FromSelection(); };
            Add(_follow);
            RegisterCallback<AttachToPanelEvent>(_ => Selection.selectionChanged += FromSelection);
            RegisterCallback<DetachFromPanelEvent>(_ => Selection.selectionChanged -= FromSelection);
        }

        void Open()
        {
            var items = _source.Items().ToList();
            var entries = new List<AgesDropdown.Entry> { new AgesDropdown.Entry { Path = "None", Payload = new HandleItem { Path = "None" } } };
            entries.AddRange(items.Select(i => new AgesDropdown.Entry { Path = i.Path, Payload = i, Checked = i.Id == _value }));
            AgesDropdown.Show(_button, _source.Title, entries, o =>
            {
                var item = (HandleItem)o;
                FollowSelection = false;
                SetValue(item.Id, item.Path);
            });
        }

        void FromSelection()
        {
            if (!FollowSelection || Selection.activeGameObject == null) return;
            if (_source.TryFromGameObject(Selection.activeGameObject, out ulong id))
                SetValue(id, Selection.activeGameObject.name);
        }

        public void SetValue(ulong id, string label)
        {
            bool changed = id != _value;
            _value = id;
            _label = id == 0 ? "None" : label;
            _button.text = _label + " ▾";
            if (changed) Changed?.Invoke(id);
        }
    }

    /// <summary>A small toggle button with a pressed look; usable outside toolbars.</summary>
    public sealed class ToolbarToggleButton : Button
    {
        bool _value;
        public event Action<bool> Changed;

        public bool Value
        {
            get => _value;
            set
            {
                if (_value == value) return;
                _value = value;
                EnableInClassList("ages-toggle--on", value);
                Changed?.Invoke(value);
            }
        }

        public ToolbarToggleButton(string text, bool value, string tip)
        {
            this.text = text;
            tooltip = tip;
            AddToClassList("ages-toggle");
            _value = value;
            EnableInClassList("ages-toggle--on", value);
            clicked += () => Value = !Value;
        }
    }
}
