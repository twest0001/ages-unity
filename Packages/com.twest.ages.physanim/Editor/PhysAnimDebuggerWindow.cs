// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>Live controls of every active ragdoll: strengths after hit reactions, and targets.</summary>
    public sealed class PhysAnimDebuggerWindow : AgesWindow
    {
        struct Row
        {
            public string ragdoll, control, angular, linear, target;
            public AgesRagdoll owner;
        }

        protected override string SystemName => PhysAnimSystem.Name;
        protected override string SystemPackage => PhysAnimSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.physanim/Documentation~/index.md";
        protected override int RefreshMs => 200;

        string _filter = "";
        readonly List<Row> _rows = new List<Row>();
        MultiColumnListView _list;
        Label _empty;

        [MenuItem("Window/AGES/Physics Animation/Debugger", false, 3100)]
        [AgesTool("com.twest.ages.physanim", "Physics Animation Debugger", Description = "Controls and targets of the active ragdolls")]
        public static void Open()
        {
            var window = GetWindow<PhysAnimDebuggerWindow>();
            window.minSize = new Vector2(560, 320);
        }

        void OnEnable() => titleContent = new GUIContent("Physics Animation",
            AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.physanim/Editor/Icons/Ragdoll.png"));

        protected override void BuildContent(VisualElement content)
        {
            var bar = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            bar.Add(new VisualElement { style = { flexGrow = 1 } });
            AddSearch(bar, text => { _filter = text; Refresh(); });
            content.Add(bar);

            _empty = new Label("No ragdoll is active. Enter Play mode with an AGES Ragdoll in the scene.");
            content.Add(_empty);

            _list = new MultiColumnListView { fixedItemHeight = 18, selectionType = SelectionType.Single, itemsSource = _rows };
            _list.style.flexGrow = 1;
            Column("Ragdoll", 140, r => r.ragdoll);
            Column("Control", 140, r => r.control);
            Column("Angular (Hz)", 90, r => r.angular);
            Column("Linear (Hz)", 90, r => r.linear);
            Column("Target position", 160, r => r.target);
            _list.selectionChanged += _ =>
            {
                int i = _list.selectedIndex;
                if (i >= 0 && i < _rows.Count && _rows[i].owner != null) Selection.activeGameObject = _rows[i].owner.gameObject;
            };
            content.Add(_list);
            Refresh();
        }

        void Column(string title, float width, System.Func<Row, string> text) => _list.columns.Add(new Column
        {
            name = title,
            title = title,
            width = width,
            makeCell = () => new Label(),
            bindCell = (e, i) => ((Label)e).text = i < _rows.Count ? text(_rows[i]) : "",
        });

        protected override void OnRefresh()
        {
            if (_list == null) return;
            _rows.Clear();
            if (Application.isPlaying)
                foreach (var ragdoll in PhysAnimLoop.Ragdolls)
                    Collect(ragdoll);
            _empty.style.display = _rows.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            _list.RefreshItems();
        }

        void Collect(AgesRagdoll ragdoll)
        {
            if (ragdoll == null || !ragdoll.IsActive || ragdoll.asset == null) return;
            var names = new Dictionary<uint, string>();
            foreach (var control in ragdoll.asset.controls) names[AgesCore.NameId(control.name)] = control.name;
            foreach (var state in ragdoll.ControlStates())
            {
                var name = names.TryGetValue(state.name_id, out var n) ? n : state.name_id.ToString("x8");
                if (!string.IsNullOrEmpty(_filter)
                    && (ragdoll.name + " " + name).IndexOf(_filter, System.StringComparison.OrdinalIgnoreCase) < 0)
                    continue;
                _rows.Add(new Row
                {
                    ragdoll = ragdoll.name,
                    control = name,
                    angular = state.data.angular_strength.ToString("0.##"),
                    linear = state.data.linear_strength.ToString("0.##"),
                    target = $"{state.target.pos.x:0.###}, {state.target.pos.y:0.###}, {state.target.pos.z:0.###}",
                    owner = ragdoll,
                });
            }
        }
    }
}
