// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.InputMapping.EditorTools
{
    /// <summary>Live players: resolved mappings in evaluation order and action values.</summary>
    [AgesCapture(860, 540, Name = "input-debugger")]
    public sealed class InputDebuggerWindow : AgesWindow
    {
        Label _text;

        protected override string SystemName => AgesInputSystem.Name;
        protected override string SystemPackage => "com.twest.ages.input";
        protected override string DocsUrl => "Packages/com.twest.ages.input/README.md";
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/Input Mapping/Input Debugger")]
        [AgesTool("com.twest.ages.input", "Input Debugger", Description = "Mappings and action values of running input players")]
        public static InputDebuggerWindow Open() => GetWindow<InputDebuggerWindow>();

        void OnEnable() => titleContent = new GUIContent("Input Debugger");

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            _text = new Label { selection = { isSelectable = true } };
            _text.style.whiteSpace = WhiteSpace.Pre;
            scroll.Add(_text);
            content.Add(scroll);
        }

        protected override void OnRefresh()
        {
            if (_text == null) return;
            if (!Application.isPlaying || AgesInputSystem.Players.Count == 0)
            {
                _text.text = "Enter Play mode with an Input Player in the scene to see its mappings here.";
                return;
            }
            var s = new StringBuilder();
            foreach (var player in AgesInputSystem.Players)
            {
                s.Append(player.name).Append('\n').Append("  Mappings, in evaluation order\n");
                foreach (var m in player.Mappings())
                {
                    var action = AgesInputSystem.ActionOf(m.action_id);
                    var context = AgesInputSystem.ContextOf(m.context_id);
                    s.Append("    ").Append(m.priority).Append("  ").Append(context ? context.name : "?")
                        .Append("  ").Append(InputKeys.PathOf(m.key_id)).Append(" → ").Append(action ? action.name : "?");
                    if ((m.flags & 1) != 0) s.Append("  (remapped)");
                    if ((m.flags & 2) != 0) s.Append("  (chorded)");
                    if ((m.flags & 4) != 0) s.Append("  (blockable)");
                    s.Append('\n');
                }
                s.Append("  Actions\n");
                foreach (var m in player.Mappings())
                {
                    var action = AgesInputSystem.ActionOf(m.action_id);
                    if (action == null) continue;
                    s.Append("    ").Append(action.name).Append("  ").Append(player.ReadVector3(action))
                        .Append(player.WasTriggered(action) ? "  triggered\n" : "\n");
                }
            }
            _text.text = s.ToString();
        }
    }
}
