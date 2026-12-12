// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Custom.EditorTools
{
    /// <summary>A cooked character model: parameters, states and the compiler's messages. The data is binary, so this is a read-only view.</summary>
    [CustomEditor(typeof(CustomCharacterModel)), CanEditMultipleObjects]
    public sealed class CustomCharacterModelInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var m = (CustomCharacterModel)target;
            var stats = new StatsPanel();
            stats.Set("Cooked", m.IsCooked ? StatsPanel.Bytes(m.Data.Length) : "no", m.IsCooked ? AgesStatus.Ok : AgesStatus.Warn);
            stats.Set("Parameters", m.Parameters.Count.ToString());
            stats.Set("States", m.States.Count.ToString());
            body.Add(stats);

            var parameters = new AgesSection("Parameters", "ages.custom.model.parameters", open: false);
            foreach (var p in m.Parameters) parameters.Add(new Label($"{p.name}   {p.min:0.##} to {p.max:0.##}   default {p.defaultInt}"));
            if (m.Parameters.Count == 0) parameters.Add(new Label("None."));
            body.Add(parameters);

            var states = new AgesSection("States", "ages.custom.model.states", open: false);
            foreach (string s in m.States) states.Add(new Label(s));
            if (m.States.Count == 0) states.Add(new Label("None."));
            body.Add(states);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var m = (CustomCharacterModel)target;
            if (!m.IsCooked) yield return AgesIssue.Warning("Not cooked: cook the character description that produces this model.", m);
            foreach (string message in m.Messages) yield return AgesIssue.Info(message, m);
        }
    }
}
