// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sockets;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Neighborhood.Editor
{
    /// <summary>
    /// The street builder: pick or create a neighborhood generator, set the seed and sizes, press Generate, and see the socket
    /// counts. Also adds a single house and opens the socket browser.
    /// </summary>
    [AgesCapture(820, 700)]
    public sealed class NeighborhoodWindow : AgesWindow
    {
        [SerializeField] NeighborhoodGenerator generator;
        ObjectField _pick;
        VisualElement _editor;
        VisualElement _stats;

        protected override string DocsUrl => NeighborhoodActions.Docs;
        protected override int RefreshMs => 1500;

        [MenuItem("Window/AGES/Neighborhood/Neighborhood Builder", priority = 40)]
        [AgesTool(NeighborhoodActions.Package, "Neighborhood Builder", Description = "Lay out streets, lots and houses from a seed and place attach sockets.", Order = 10)]
        public static void Open() => GetWindow<NeighborhoodWindow>().Show();

        protected override void BuildContent(VisualElement content)
        {
            if (generator == null) generator = Object.FindAnyObjectByType<NeighborhoodGenerator>();
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            _pick = new ObjectField("Neighborhood") { objectType = typeof(NeighborhoodGenerator), allowSceneObjects = true, value = generator };
            _pick.style.flexGrow = 1;
            _pick.RegisterValueChangedCallback(e => { generator = e.newValue as NeighborhoodGenerator; Rebuild(); });
            bar.Add(_pick);
            bar.Add(new Button(() => { generator = NeighborhoodActions.CreateGenerator(null, false); _pick.SetValueWithoutNotify(generator); Rebuild(); }) { text = "New neighborhood", tooltip = "Add an empty neighborhood generator to the open scene." });
            bar.Add(new Button(() => NeighborhoodActions.CreateHouse()) { text = "Add one house", tooltip = "Add a single house with its sockets." });
            bar.Add(new Button(SocketBrowserOpen) { text = "Socket browser" });
            content.Add(bar);

            _editor = new ScrollView();
            _editor.style.flexGrow = 1;
            content.Add(_editor);
            _stats = new VisualElement();
            content.Add(_stats);
            Rebuild();
        }

        static void SocketBrowserOpen() => Ages.Sockets.Editor.SocketBrowserWindow.Open();

        void Rebuild()
        {
            if (_editor == null) return;
            _editor.Clear();
            if (generator == null)
            {
                var empty = new Label("No neighborhood in the open scenes. Add one: GameObject > AGES > Neighborhood > Neighborhood, or press New neighborhood.");
                empty.AddToClassList("ages-empty");
                _editor.Add(empty);
                return;
            }
            _editor.Add(new InspectorElement(generator));
        }

        protected override void OnRefresh()
        {
            if (_stats == null) return;
            _stats.Clear();
            if (generator == null) return;
            var counts = NeighborhoodActions.SocketCounts(generator.gameObject);
            var panel = new StatsPanel();
            panel.Set("Lots", generator.GetComponentsInChildren<Lot>(true).Length.ToString());
            panel.Set("Houses", generator.GetComponentsInChildren<HouseAuthoring>(true).Length.ToString());
            foreach (var type in HouseSockets.All) panel.Set(type, counts.TryGetValue(type, out int n) ? n.ToString() : "0");
            _stats.Add(panel);
        }

        protected override string StatusText() => generator == null ? base.StatusText() : $"{generator.name} · seed {generator.settings.seed} · {base.StatusText()}";
    }
}
