// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Nav.Editor
{
    /// <summary>Live worlds and their agents' status.</summary>
    [AgesCapture(860, 600)]
    sealed class NavDebuggerWindow : AgesWindow
    {
        static readonly string[] s_Status = { "idle", "waiting", "paused", "moving" };

        Label _worlds;
        ListView _list;
        readonly List<NavAgent> _agents = new List<NavAgent>();

        protected override string SystemName => NavSystem.Name;
        protected override string SystemPackage => NavSystem.Package;
        protected override string DocsUrl => "docs/systems/nav/EDITOR.md";
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Navigation/Debugger", priority = 101)]
        [AgesTool(NavSystem.Package, "Nav Debugger", Order = 20, Description = "Worlds, agents and their paths.")]
        public static void Open()
        {
            var w = GetWindow<NavDebuggerWindow>();
            w.titleContent = new GUIContent("Nav Debugger");
            w.minSize = new Vector2(420, 280);
        }

        protected override void BuildContent(VisualElement content)
        {
            _worlds = new Label();
            content.Add(_worlds);
            _list = new ListView(_agents, 18, () => new Label(), (e, i) => ((Label)e).text = Row(_agents[i]));
            _list.AddToClassList("ages-grow");
            _list.selectionChanged += picked =>
            {
                foreach (var item in picked)
                    if (item is NavAgent agent && agent != null) Selection.activeObject = agent.gameObject;
            };
            content.Add(_list);
        }

        static string Row(NavAgent a) => a == null
            ? ""
            : $"{a.name}   {(a.Status >= 0 && a.Status < s_Status.Length ? s_Status[a.Status] : "?")}   " +
              $"{a.RemainingDistance:0.00} to go   {a.DesiredVelocity.magnitude:0.00}/s";

        protected override void OnRefresh()
        {
            var text = new StringBuilder();
            foreach (var w in NavWorld.Live)
            {
                if (!w.IsCreated) continue;
                var info = w.Info;
                text.AppendLine($"{w.name}: {info.tile_count} tiles, {info.poly_count} polygons, {info.agent_count} agents, " +
                                $"{info.link_count} links");
            }
            _worlds.text = text.Length > 0 ? text.ToString() : "No live NavWorld (enter Play Mode).";
            _agents.Clear();
            _agents.AddRange(FindObjectsByType<NavAgent>(FindObjectsInactive.Exclude));
            _list.RefreshItems();
        }
    }
}
