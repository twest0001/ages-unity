// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.IK.Editor
{
    /// <summary>Every IK character in Play mode: goals, errors, stretch, and the batch timings in milliseconds.</summary>
    public sealed class IkDebuggerWindow : AgesWindow
    {
        Label _text;

        protected override string SystemName => IkSystem.Name;
        protected override string SystemPackage => IkSystem.Package;
        protected override int RefreshMs => 200;

        [MenuItem("Window/AGES/IK/IK Debugger")]
        [AgesTool(IkSystem.Package, "IK Debugger", Description = "Goals, errors and timings of the IK characters in Play mode")]
        public static void Open() => GetWindow<IkDebuggerWindow>("IK Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _text = new Label();
            _text.selection.isSelectable = true;
            content.Add(_text);
        }

        static readonly string[] Kinds = { "?", "limb", "grip", "foot", "aim", "full body" };

        protected override void OnRefresh()
        {
            if (_text == null) return;
            if (!EditorApplication.isPlaying || AgesIkRunner.CharacterCount == 0)
            {
                _text.text = "Enter Play mode with an IK Character in the scene to see its goals.";
                return;
            }
            var s = AgesIkRunner.Stats;
            var text = new StringBuilder();
            text.AppendLine($"{s.characters} characters, {s.bones} bones, {s.goals} goals: {s.totalMs:0.00} ms " +
                            $"(goals {s.gatherMs:0.00}, jobs {s.jobsMs:0.00}, results {s.applyMs:0.00})");
            foreach (var c in AgesIkRunner.Characters)
            {
                if (c == null) continue;
                text.AppendLine();
                text.AppendLine(c.Rig == null ? $"{c.name}: {c.Error}" : c.name);
                foreach (var r in c.Reports)
                {
                    string kind = r.kind >= 0 && r.kind < Kinds.Length ? Kinds[r.kind] : "?";
                    text.AppendLine($"    {kind} {r.name}: error {r.error * 100f:0.0} cm, stretch {r.stretch:0.00}{(r.outOfReach ? ", out of reach" : "")}");
                }
            }
            _text.text = text.ToString();
        }
    }
}
