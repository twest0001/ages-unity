// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Native log messages with level toggles, a system filter, search, copy and clear.
    /// Pass a system name to pin the view to one library (system debuggers).
    /// </summary>
    public sealed class LogView : VisualElement
    {
        readonly string _pinnedSystem;
        readonly List<AgesLogBuffer.Entry> _visible = new List<AgesLogBuffer.Entry>();
        readonly ListView _list;
        readonly ToolbarToggle _info, _warn, _error;
        readonly ToolbarSearchField _search;
        readonly ToolbarMenu _systemMenu;
        string _system;
        bool _dirty = true;

        public ToolbarSearchField SearchField => _search;

        public LogView(string system = null)
        {
            _pinnedSystem = system;
            _system = system;
            AddToClassList("ages-log");
            style.flexGrow = 1;

            var bar = new Toolbar();
            _info = Toggle(bar, "Info", "Ages.Log.Info");
            _warn = Toggle(bar, "Warnings", "Ages.Log.Warn");
            _error = Toggle(bar, "Errors", "Ages.Log.Error");
            if (system == null)
            {
                _systemMenu = new ToolbarMenu { text = "All systems" };
                _systemMenu.RegisterCallback<PointerDownEvent>(_ => FillSystemMenu(), TrickleDown.TrickleDown);
                bar.Add(_systemMenu);
            }
            bar.Add(new ToolbarSpacer { flex = true });
            _search = new ToolbarSearchField();
            _search.RegisterValueChangedCallback(_ => MarkDirty());
            bar.Add(_search);
            bar.Add(new ToolbarButton(Copy) { text = "Copy", tooltip = "Copy the visible lines" });
            bar.Add(new ToolbarButton(AgesLogBuffer.Clear) { text = "Clear" });
            Add(bar);

            _list = new ListView(_visible, 16, MakeRow, BindRow)
            {
                virtualizationMethod = CollectionVirtualizationMethod.FixedHeight,
                selectionType = SelectionType.Multiple,
            };
            _list.AddToClassList("ages-log__list");
            Add(_list);

            RegisterCallback<AttachToPanelEvent>(_ => { AgesLogBuffer.Changed += MarkDirty; MarkDirty(); });
            RegisterCallback<DetachFromPanelEvent>(_ => AgesLogBuffer.Changed -= MarkDirty);
            schedule.Execute(Rebuild).Every(200);
        }

        ToolbarToggle Toggle(Toolbar bar, string text, string pref)
        {
            var t = new ToolbarToggle { text = text, value = EditorPrefs.GetBool(pref, true) };
            t.RegisterValueChangedCallback(e => { EditorPrefs.SetBool(pref, e.newValue); MarkDirty(); });
            bar.Add(t);
            return t;
        }

        void FillSystemMenu()
        {
            var m = _systemMenu.menu;
            m.MenuItems().Clear();
            m.AppendAction("All systems", _ => { _system = null; _systemMenu.text = "All systems"; MarkDirty(); },
                _ => _system == null ? DropdownMenuAction.Status.Checked : DropdownMenuAction.Status.Normal);
            foreach (string s in AgesLogBuffer.Systems.OrderBy(x => x))
            {
                string name = s;
                m.AppendAction(name, _ => { _system = name; _systemMenu.text = name; MarkDirty(); },
                    _ => _system == name ? DropdownMenuAction.Status.Checked : DropdownMenuAction.Status.Normal);
            }
        }

        void MarkDirty() => _dirty = true;

        void Rebuild()
        {
            if (!_dirty) return;
            _dirty = false;
            bool atEnd = _visible.Count == 0 || _list.selectedIndex < 0;
            _visible.Clear();
            string q = _search.value;
            foreach (var e in AgesLogBuffer.Entries)
            {
                bool levelOk = e.Type == LogType.Log ? _info.value : e.Type == LogType.Warning ? _warn.value : _error.value;
                if (!levelOk) continue;
                if (_system != null && e.System != _system) continue;
                if (!string.IsNullOrEmpty(q) && e.Message.IndexOf(q, System.StringComparison.OrdinalIgnoreCase) < 0 &&
                    e.System.IndexOf(q, System.StringComparison.OrdinalIgnoreCase) < 0) continue;
                _visible.Add(e);
            }
            _list.RefreshItems();
            if (atEnd && _visible.Count > 0) _list.ScrollToItem(_visible.Count - 1);
        }

        static VisualElement MakeRow()
        {
            var row = new VisualElement();
            row.AddToClassList("ages-log__row");
            foreach (string cls in new[] { "ages-log__time", "ages-log__system", "ages-log__text" })
            {
                var l = new Label();
                l.AddToClassList(cls);
                row.Add(l);
            }
            return row;
        }

        void BindRow(VisualElement row, int i)
        {
            var e = _visible[i];
            ((Label)row[0]).text = e.Time.ToString("HH:mm:ss");
            ((Label)row[1]).text = e.System;
            ((Label)row[2]).text = e.Message;
            row.EnableInClassList("ages-log__row--warn", e.Type == LogType.Warning);
            row.EnableInClassList("ages-log__row--error", e.Type == LogType.Error || e.Type == LogType.Exception || e.Type == LogType.Assert);
        }

        void Copy()
        {
            var lines = _list.selectedIndices.Any() ? _list.selectedIndices.OrderBy(i => i).Select(i => _visible[i]) : _visible;
            var s = new StringBuilder();
            foreach (var e in lines) s.AppendLine($"{e.Time:HH:mm:ss} [{e.System}] {e.Type}: {e.Message}");
            EditorGUIUtility.systemCopyBuffer = s.ToString();
        }
    }
}
