// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Dialog.EditorTools
{
    /// <summary>
    /// A node list with the selected node's fields beside it, until the graph editor
    /// exists. Links are picked from a menu; problems are listed with fixes.
    /// </summary>
    [CustomEditor(typeof(DialogueAsset))]
    [CanEditMultipleObjects]
    public sealed class DialogueAssetEditor : AgesInspector
    {
        DialogueAsset Asset => (DialogueAsset)target;

        readonly List<int> _rows = new List<int>(); // indices into Asset.nodes that match the search
        ListView _list;
        VisualElement _detail;
        CookStatusView _cook;
        string _search = "";
        int _selected = -1;

        protected override void BuildBody(VisualElement body)
        {
            if (targets.Length > 1)
            {
                AddFields(body); // mixed values show as such
                return;
            }

            var variables = new AgesSection("Variables", "ages.dialog.variables");
            variables.Add(Field("variables"));
            body.Add(variables);

            var entries = new AgesSection("Entry points", "ages.dialog.entries");
            entries.Add(Field("entries"));
            var entryLink = new Button { text = "Link an entry to a node…" };
            entryLink.clicked += () => EntryLinkMenu(entryLink);
            entries.Add(entryLink);
            body.Add(entries);

            var nodes = new AgesSection("Nodes", "ages.dialog.nodes");
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            bar.Add(new Button(() => Add(DialogueNodeKind.Line)) { text = "Add line" });
            var other = new Button { text = "Add…" };
            other.clicked += () => AddMenu(other);
            bar.Add(other);
            bar.Add(new Button(Delete) { text = "Delete", tooltip = "Delete the selected node and the links to it" });
            var search = new ToolbarSearchField();
            search.AddToClassList("ages-grow");
            search.RegisterValueChangedCallback(e => { _search = e.newValue ?? ""; RebuildList(); });
            bar.Add(search);
            nodes.Add(bar);

            _list = new ListView
            {
                itemsSource = _rows,
                fixedItemHeight = 18,
                selectionType = SelectionType.Single,
                makeItem = () =>
                {
                    var label = new Label();
                    label.AddToClassList("ages-ellipsis");
                    return label;
                },
                bindItem = (e, row) => ((Label)e).text = row < _rows.Count ? Summary(_rows[row]) : "",
            };
            _list.style.minHeight = 140;
            _list.style.maxHeight = 320;
            _list.selectionChanged += _ => Show(_list.selectedIndex >= 0 && _list.selectedIndex < _rows.Count
                ? _rows[_list.selectedIndex] : -1);
            nodes.Add(_list);
            _detail = new VisualElement();
            nodes.Add(_detail);
            body.Add(nodes);

            var linked = new AgesSection("Linked dialogues", "ages.dialog.linked", open: false);
            linked.Add(Field("linkedAssets"));
            body.Add(linked);

            _cook = new CookStatusView(Cook);
            body.Add(_cook);
            if (EditorApplication.isPlaying)
                body.Add(new Button(Apply)
                {
                    text = "Apply to running conversations",
                    tooltip = "Registers the new blob; conversations keep their node and variables",
                });

            body.TrackSerializedObjectValue(serializedObject, _ => { RebuildList(); UpdateCook(); });
            Undo.undoRedoPerformed -= OnUndo; // the GUI can be built again
            Undo.undoRedoPerformed += OnUndo;
            RebuildList();
            UpdateCook();
        }

        void OnDisable() => Undo.undoRedoPerformed -= OnUndo;

        void OnUndo()
        {
            if (target == null) return;
            serializedObject.Update();
            Asset.Invalidate();
            RebuildList();
            Show(_selected);
            UpdateCook();
            Revalidate();
        }

        // ---- nodes -------------------------------------------------------------

        string Summary(int i)
        {
            if (i < 0 || i >= Asset.nodes.Count) return "";
            var n = Asset.nodes[i];
            string what = n.kind == DialogueNodeKind.Line ? $"{n.speaker}: {n.text}"
                : n.kind == DialogueNodeKind.Link ? $"→ {n.linkEntry}"
                : n.kind == DialogueNodeKind.Action ? (n.task != null ? n.task.name : "(no task)")
                : "";
            string choice = n.choices.Count > 0 ? $"  [{n.choices[0].text}]" : "";
            return $"{n.id}  {ObjectNames.NicifyVariableName(n.kind.ToString())}  {what}{choice}".Replace('\n', ' ');
        }

        void RebuildList()
        {
            if (_list == null) return;
            _rows.Clear();
            for (int i = 0; i < Asset.nodes.Count; i++)
                if (_search.Length == 0 || Summary(i).IndexOf(_search, StringComparison.OrdinalIgnoreCase) >= 0)
                    _rows.Add(i);
            _list.RefreshItems();
        }

        void Show(int node)
        {
            _selected = node;
            if (_detail == null) return;
            _detail.Clear();
            serializedObject.Update();
            var array = serializedObject.FindProperty("nodes");
            if (node < 0 || node >= array.arraySize) return;
            var field = new PropertyField(array.GetArrayElementAtIndex(node), $"Node {Asset.nodes[node].id}");
            field.Bind(serializedObject);
            array.GetArrayElementAtIndex(node).isExpanded = true;
            _detail.Add(field);
            var link = new Button { text = "Add link to…" };
            link.clicked += () => LinkMenu(link, node);
            _detail.Add(link);
        }

        void Change(string action, Action change)
        {
            AgesUndo.Modify(Asset, action, () =>
            {
                change();
                Asset.Invalidate();
            });
            serializedObject.Update();
            RebuildList();
            Show(_selected < Asset.nodes.Count ? _selected : -1);
            UpdateCook();
        }

        void Add(DialogueNodeKind kind)
        {
            Change("Add Dialogue Node", () => Asset.AddNode(kind));
            _search = "";
            RebuildList();
            _list.SetSelection(_rows.Count - 1);
        }

        void AddMenu(VisualElement anchor)
        {
            var menu = new GenericMenu();
            foreach (DialogueNodeKind kind in Enum.GetValues(typeof(DialogueNodeKind)))
            {
                var k = kind;
                menu.AddItem(new GUIContent(ObjectNames.NicifyVariableName(k.ToString())), false, () => Add(k));
            }
            menu.DropDown(anchor.worldBound);
        }

        void Delete()
        {
            if (_selected < 0 || _selected >= Asset.nodes.Count) return;
            uint id = Asset.nodes[_selected].id;
            int at = _selected;
            _selected = -1;
            _list.ClearSelection();
            Change("Delete Dialogue Node", () => RemoveNode(Asset, at, id));
        }

        static void RemoveNode(DialogueAsset asset, int index, uint id)
        {
            asset.nodes.RemoveAt(index);
            foreach (var n in asset.nodes) n.links.RemoveAll(l => l == id);
            foreach (var e in asset.entries) e.links.RemoveAll(l => l == id);
        }

        // A '/' would open a submenu.
        static string MenuText(string s) => s.Replace('/', '∕');

        void LinkMenu(VisualElement anchor, int from)
        {
            var menu = new GenericMenu();
            for (int i = 0; i < Asset.nodes.Count; i++)
            {
                uint id = Asset.nodes[i].id;
                menu.AddItem(new GUIContent(MenuText(Summary(i))), Asset.nodes[from].links.Contains(id),
                    () => Change("Link Dialogue Node", () =>
                    {
                        var links = Asset.nodes[from].links;
                        if (!links.Remove(id)) links.Add(id);
                    }));
            }
            menu.DropDown(anchor.worldBound);
        }

        void EntryLinkMenu(VisualElement anchor)
        {
            var menu = new GenericMenu();
            for (int e = 0; e < Asset.entries.Count; e++)
                for (int i = 0; i < Asset.nodes.Count; i++)
                {
                    var entry = Asset.entries[e];
                    uint id = Asset.nodes[i].id;
                    menu.AddItem(new GUIContent($"{MenuText(entry.name)}/{MenuText(Summary(i))}"), entry.links.Contains(id),
                        () => Change("Link Entry Point", () =>
                        {
                            if (!entry.links.Remove(id)) entry.links.Add(id);
                        }));
                }
            if (menu.GetItemCount() == 0) menu.AddDisabledItem(new GUIContent("Add an entry point and a node first"));
            menu.DropDown(anchor.worldBound);
        }

        // ---- cooking -----------------------------------------------------------

        void Cook()
        {
            AgesUndo.Record(Asset, "Cook Dialogue");
            try { Asset.Cook(); }
            catch (InvalidOperationException) { } // shown by the cook view and the issue list
            EditorUtility.SetDirty(Asset);
            serializedObject.Update();
            UpdateCook();
        }

        void UpdateCook()
        {
            if (_cook == null || target == null) return;
            ulong hash = 14695981039346656037UL;
            var blob = serializedObject.FindProperty("cooked");
            int size = Asset.CookedSize;
            for (int i = 0; size > 0 && i < blob.arraySize; i++)
                hash = unchecked((hash ^ (byte)blob.GetArrayElementAtIndex(i).intValue) * 1099511628211UL);
            _cook.Set(size, hash, null, false, Asset.CookError);
        }

        void Apply()
        {
            try { DialogueWorld.Register(Asset); }
            catch (Exception e) { Debug.LogWarning($"[ages] {Asset.name}: {e.Message}", Asset); }
        }

        // ---- validation ----------------------------------------------------------

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (DialogueAsset)target;
            foreach (var p in asset.Problems())
            {
                var issue = p.error ? AgesIssue.Error(p.message, asset) : AgesIssue.Warning(p.message, asset);
                var (label, fix) = Fix(asset, p);
                yield return fix == null ? issue : issue.WithFix(label, () => Run(asset, label, fix));
            }
        }

        void Run(DialogueAsset asset, string name, Action fix)
        {
            AgesUndo.Modify(asset, name, () =>
            {
                fix();
                asset.EnsureIds();
                asset.Invalidate();
            });
            serializedObject.Update();
            RebuildList();
            Show(_selected < Asset.nodes.Count ? _selected : -1);
            UpdateCook();
        }

        static (string, Action) Fix(DialogueAsset asset, DialogueProblem p)
        {
            switch (p.kind)
            {
                case DialogueProblemKind.NoEntry:
                    return ("Add start line", () =>
                    {
                        var node = asset.nodes.Count > 0 ? asset.nodes[0] : asset.AddNode(DialogueNodeKind.Line);
                        if (asset.entries.Count == 0)
                        {
                            var entry = new DialogueAsset.Entry();
                            entry.links.Add(node.id);
                            asset.entries.Add(entry);
                        }
                    });
                case DialogueProblemKind.DanglingLink:
                    return ("Remove link", () =>
                    {
                        if (p.node >= 0) asset.nodes[p.node].links.RemoveAll(l => l == p.link);
                        else asset.entries[p.entry].links.RemoveAll(l => l == p.link);
                    });
                case DialogueProblemKind.UnknownVariable when !string.IsNullOrEmpty(p.name):
                    return ("Declare variable", () => asset.variables.Add(new DialogueAsset.Variable
                    {
                        name = p.name,
                        type = DialogueVariableType.Int,
                    }));
                case DialogueProblemKind.RepeatNeedsInt:
                    return ("Make it an int", () =>
                    {
                        int i = asset.VariableIndex(p.name);
                        var v = asset.variables[i];
                        v.type = DialogueVariableType.Int;
                        asset.variables[i] = v;
                    });
                case DialogueProblemKind.EntryNotInAsset:
                    return ("Add entry point", () => asset.entries.Add(new DialogueAsset.Entry { name = p.name }));
                case DialogueProblemKind.EffectsOnEnd:
                    return ("Remove effects", () => asset.nodes[p.node].effects.Clear());
                case DialogueProblemKind.Unreachable:
                    return ("Delete node", () => RemoveNode(asset, p.node, asset.nodes[p.node].id));
                default:
                    return (null, null);
            }
        }
    }
}
