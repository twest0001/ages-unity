// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Nav.Editor
{
    /// <summary>Agent types, areas and baking for the open scenes.</summary>
    [AgesCapture(900, 640)]
    sealed class NavigationWindow : AgesWindow
    {
        enum Tab { AgentTypes, Areas, Bake }

        [SerializeField] Tab _tab;
        VisualElement _body;

        protected override string SystemName => NavSystem.Name;
        protected override string SystemPackage => NavSystem.Package;
        protected override string DocsUrl => "docs/systems/nav/EDITOR.md";

        [MenuItem("Window/AGES/Navigation/Navigation", priority = 100)]
        [AgesTool(NavSystem.Package, "Navigation", Order = 10, Description = "Agent types, areas and baking.")]
        public static void Open()
        {
            var w = GetWindow<NavigationWindow>();
            w.titleContent = new GUIContent("Navigation");
            w.minSize = new Vector2(420, 320);
        }

        protected override void BuildContent(VisualElement content)
        {
            var tabs = new EnumField(_tab);
            tabs.RegisterValueChangedCallback(e =>
            {
                _tab = (Tab)e.newValue;
                Rebuild();
            });
            Toolbar.Add(tabs);
            _body = new ScrollView();
            _body.AddToClassList("ages-grow");
            content.Add(_body);
            Rebuild();
        }

        void Rebuild()
        {
            _body.Clear();
            switch (_tab)
            {
                case Tab.AgentTypes: Assets<NavAgentType>(); break;
                case Tab.Areas: Assets<NavAreaTable>(); break;
                default: Bake(); break;
            }
            Refresh();
        }

        void Assets<T>() where T : ScriptableObject
        {
            foreach (string guid in AssetDatabase.FindAssets("t:" + typeof(T).Name))
            {
                var asset = AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(guid));
                if (asset == null) continue;
                var fold = new Foldout { text = asset.name, value = false };
                fold.Add(new InspectorElement(asset));
                _body.Add(fold);
            }
            _body.Add(new Button(() =>
            {
                var asset = CreateInstance<T>();
                AssetDatabase.CreateAsset(asset, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Navigation"), typeof(T).Name));
                AgesUndo.Created(asset, "Create " + typeof(T).Name);
                Rebuild();
            }) { text = "New " + ObjectNames.NicifyVariableName(typeof(T).Name) });
        }

        void Bake()
        {
            var surfaces = FindObjectsByType<NavSurface>(FindObjectsInactive.Exclude);
            foreach (var surface in surfaces)
            {
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var name = new Button(() => Selection.activeObject = surface.gameObject) { text = surface.name };
                name.AddToClassList("ages-grow");
                row.Add(name);
                row.Add(new Button(() => { NavBaking.Bake(surface); Refresh(); }) { text = "Bake" });
                _body.Add(row);
            }
            if (surfaces.Length == 0) _body.Add(new Label("No NavSurface in the open scenes."));
        }

        protected override void OnRefresh()
        {
            var issues = new List<AgesIssue>();
            foreach (var w in FindObjectsByType<NavWorld>(FindObjectsInactive.Exclude)) issues.AddRange(NavChecks.World(w));
            foreach (var s in FindObjectsByType<NavSurface>(FindObjectsInactive.Exclude)) issues.AddRange(NavChecks.Surface(s));
            Issues.Set(issues);
        }
    }
}
