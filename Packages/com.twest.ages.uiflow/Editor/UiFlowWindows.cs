// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.UiFlow.EditorTools
{
    [AgesCapture(900, 600)]
    public sealed class UiFlowDebuggerWindow : AgesWindow
    {
        protected override string SystemName => "uiflow";
        protected override string SystemPackage => "com.twest.ages.uiflow";
        protected override int RefreshMs => 250;

        ScrollView m_List;

        [MenuItem("Window/AGES/UI Flow/Debugger")]
        [AgesTool("com.twest.ages.uiflow", "UI Flow Debugger", Description = "Screens, input and prompts of the players in Play Mode.", Order = 0)]
        static void Open() => GetWindow<UiFlowDebuggerWindow>("UI Flow Debugger");

        protected override void BuildContent(VisualElement content)
        {
            m_List = new ScrollView();
            m_List.style.flexGrow = 1;
            content.Add(m_List);
        }

        protected override void OnRefresh()
        {
            if (m_List == null) return;
            m_List.Clear();
            if (!EditorApplication.isPlaying)
            {
                m_List.Add(new Label("Enter Play Mode to see the players."));
                return;
            }
            foreach (var player in Object.FindObjectsByType<AgesUiFlowPlayer>())
            {
                var fold = new Foldout { text = $"{player.name}: {player.InputType}{(player.GameInputBlocked ? ", game input blocked" : "")}" };
                fold.Add(new Button(() => Selection.activeObject = player) { text = "Select" });
                foreach (var line in player.Describe()) fold.Add(new Label(line));
                foreach (var entry in player.ActionBarEntries())
                    fold.Add(new Label($"bar: {entry.DisplayName}"));
                m_List.Add(fold);
            }
        }
    }

    [AgesCapture(900, 600)]
    public sealed class UiActionCatalogWindow : AgesWindow
    {
        protected override string SystemName => "uiflow";
        protected override string SystemPackage => "com.twest.ages.uiflow";

        ScrollView m_Table;
        string m_Search = "";

        [MenuItem("Window/AGES/UI Flow/Action Catalog")]
        [AgesTool("com.twest.ages.uiflow", "Action Catalog", Description = "Actions, their keys and the problems found.", Order = 1)]
        static void Open() => GetWindow<UiActionCatalogWindow>("Action Catalog");

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, s => { m_Search = s ?? ""; Refresh(); });
            m_Table = new ScrollView();
            m_Table.style.flexGrow = 1;
            content.Add(m_Table);
        }

        protected override void OnRefresh()
        {
            if (m_Table == null) return;
            m_Table.Clear();
            foreach (var set in UiFlowValidation.Load<UiActionSet>())
            {
                m_Table.Add(new Button(() => Selection.activeObject = set) { text = set.name });
                foreach (var a in set.actions)
                {
                    if (m_Search.Length > 0 && (a.name ?? "").IndexOf(m_Search, System.StringComparison.OrdinalIgnoreCase) < 0) continue;
                    var keys = new System.Text.StringBuilder();
                    foreach (var k in a.keys) keys.Append(k.key).Append(k.holdTime > 0 ? " (hold)  " : "  ");
                    m_Table.Add(new Label($"{a.name}: {keys}"));
                }
            }
            Issues.Set(UiFlowValidation.All());
        }
    }
}
