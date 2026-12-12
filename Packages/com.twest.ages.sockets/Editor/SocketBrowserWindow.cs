// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;

namespace Ages.Sockets.Editor
{
    /// <summary>Lists every socket in the open scenes by type, with search, ping and a one-click "add socket".</summary>
    [AgesCapture(760, 520)]
    public sealed class SocketBrowserWindow : AgesWindow
    {
        MultiColumnListView _list;
        readonly List<InteractionSocket> _rows = new List<InteractionSocket>();
        string _filter = "";
        string _type = "(all types)";
        DropdownField _typePick;

        protected override string DocsUrl => SocketTypes.Docs;
        protected override int RefreshMs => 1500;

        [MenuItem("Window/AGES/Interaction Sockets/Socket Browser", priority = 40)]
        [AgesTool("com.twest.ages.sockets", "Socket Browser", Description = "List, find and add interaction sockets in the open scenes.", Order = 10)]
        public static void Open() => GetWindow<SocketBrowserWindow>().Show();

        /// <summary>Sockets in the loaded scenes (also inactive ones), matching the filters.</summary>
        public static List<InteractionSocket> Collect(string filter, string type)
        {
            var list = new List<InteractionSocket>();
            for (int i = 0; i < SceneManager.sceneCount; i++)
            {
                var scene = SceneManager.GetSceneAt(i);
                if (!scene.isLoaded) continue;
                foreach (var root in scene.GetRootGameObjects()) list.AddRange(InteractionSockets.In(root));
            }
            return list.Where(s => (type == null || type.StartsWith("(") || s.socketType == type) &&
                                   (string.IsNullOrEmpty(filter) || s.Label.IndexOf(filter, System.StringComparison.OrdinalIgnoreCase) >= 0 ||
                                    s.socketType.IndexOf(filter, System.StringComparison.OrdinalIgnoreCase) >= 0))
                       .OrderBy(s => s.socketType).ThenBy(s => s.Label).ToList();
        }

        protected override void BuildContent(VisualElement content)
        {
            var bar = new Toolbar();
            AddSearch(bar, f => { _filter = f ?? ""; Fill(); }).style.flexGrow = 1;
            _typePick = new DropdownField(new List<string> { "(all types)" }, 0);
            _typePick.RegisterValueChangedCallback(e => { _type = e.newValue; Fill(); });
            bar.Add(_typePick);
            bar.Add(new ToolbarButton(() =>
            {
                foreach (var go in Selection.gameObjects) SocketTypes.Add(go, _type.StartsWith("(") ? "generic" : _type);
                Fill();
            }) { text = "Add to selection", tooltip = "Adds a socket (of the chosen type) to each selected object." });
            content.Add(bar);

            _list = new MultiColumnListView { fixedItemHeight = 20, selectionType = SelectionType.Multiple, itemsSource = _rows };
            _list.style.flexGrow = 1;
            _list.columns.Add(Column("Name", 200, (l, s) => l.text = s.Label));
            _list.columns.Add(Column("Type", 150, (l, s) => l.text = s.socketType));
            _list.columns.Add(Column("Size", 90, (l, s) => l.text = $"{s.size.x:0.##} × {s.size.y:0.##} m"));
            _list.columns.Add(Column("Use", 80, (l, s) => l.text = $"{s.Occupants.Count}/{s.capacity}"));
            _list.selectionChanged += items => Selection.objects = items.OfType<InteractionSocket>().Select(s => (Object)s.gameObject).ToArray();
            content.Add(_list);

            var empty = new Label("No interaction sockets in the open scenes. Select an object and press Add to selection, or build a house with the Neighborhood Builder.");
            empty.AddToClassList("ages-empty");
            empty.name = "empty";
            content.Add(empty);
            Fill();
        }

        static Column Column(string title, float width, System.Action<Label, InteractionSocket> bind) => new Column
        {
            title = title, width = width, makeCell = () => new Label(),
            bindCell = (e, i) => { var s = ((MultiColumnListView)e.GetFirstAncestorOfType<MultiColumnListView>()).itemsSource[i] as InteractionSocket; if (s != null) bind((Label)e, s); }
        };

        void Fill()
        {
            if (_list == null) return;
            _rows.Clear();
            _rows.AddRange(Collect(_filter, _type));
            _list.RefreshItems();
            rootVisualElement.Q("empty").style.display = _rows.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
        }

        protected override void OnRefresh()
        {
            if (_typePick == null) return;
            var choices = new List<string> { "(all types)" };
            choices.AddRange(SocketTypes.Known());
            if (!choices.SequenceEqual(_typePick.choices)) _typePick.choices = choices;
            Fill();
        }

        protected override string StatusText() => $"{_rows.Count} sockets · {base.StatusText()}";
    }
}
