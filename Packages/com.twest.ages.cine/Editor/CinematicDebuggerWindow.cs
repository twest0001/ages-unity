// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Editor
{
    /// <summary>The cinematic players in the open scenes, with transport and problems.</summary>
    [AgesCapture(640, 360)]
    internal sealed class CinematicDebuggerWindow : AgesWindow
    {
        protected override string SystemName => CineSystem.Name;
        protected override string SystemPackage => CineSystem.Package;
        protected override int RefreshMs => 500;

        VisualElement _list;
        string _shown;

        [MenuItem("Window/AGES/Cinematics/Cinematic Debugger")]
        [AgesTool(CineSystem.Package, "Cinematic Debugger", Description = "Players in the open scenes", Order = 1)]
        public static CinematicDebuggerWindow Open()
        {
            var w = GetWindow<CinematicDebuggerWindow>();
            w.titleContent = new GUIContent("Cinematics");
            return w;
        }

        protected override void BuildContent(VisualElement content)
        {
            _shown = null;
            _list = new ScrollView();
            content.Add(_list);
            OnRefresh();
        }

        protected override void OnRefresh()
        {
            var players = Object.FindObjectsByType<CinematicPlayer>(FindObjectsInactive.Exclude);
            Issues.Set(players.SelectMany(CinematicChecks.Player));

            // Rebuild the rows only when something shown has changed, so clicks are not lost.
            var key = Application.isPlaying + ";" + string.Join(";",
                players.Select(p => p.name + "|" + (p.sequence ? p.sequence.name : "")));
            if (key == _shown) return;
            _shown = key;

            _list.Clear();
            if (players.Length == 0)
                _list.Add(new HelpBox("No Cinematic Player in the open scenes. Add one with " +
                                      "GameObject > AGES > Cinematics > Cinematic Player.", HelpBoxMessageType.Info));
            foreach (var player in players)
            {
                var row = new VisualElement { style = { flexDirection = FlexDirection.Row } };
                var name = new Button(() => Selection.activeObject = player)
                {
                    text = player.name, tooltip = "Select this player"
                };
                row.Add(name);
                row.Add(new Label(player.sequence ? player.sequence.name : "(no sequence)") { style = { flexGrow = 1 } });
                var transport = new VisualElement { style = { flexDirection = FlexDirection.Row } };
                transport.Add(new Button(player.Play) { text = "Play" });
                transport.Add(new Button(player.Pause) { text = "Pause" });
                transport.Add(new Button(player.Stop) { text = "Stop" });
                transport.SetEnabled(Application.isPlaying);
                row.Add(transport);
                _list.Add(row);
            }
        }
    }
}
