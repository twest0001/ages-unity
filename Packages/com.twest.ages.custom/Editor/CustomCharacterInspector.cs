// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Custom.EditorTools
{
    [CustomEditor(typeof(CustomCharacter)), CanEditMultipleObjects]
    sealed class CustomCharacterInspector : AgesInspector
    {
        VisualElement m_Parameters;
        CustomCharacterModel m_Shown;
        Label m_Stats;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body, "m_Values", "m_State");
            m_Parameters = new VisualElement();
            body.Add(m_Parameters);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => Each("Randomise Character", c => c.Randomize(System.Environment.TickCount))) { text = "Randomise" });
            row.Add(new Button(() => Each("Reset Character", c => c.ResetParameters())) { text = "Reset" });
            row.Add(new Button(() => { foreach (var c in Targets()) c.MarkDirty(); }) { text = "Rebuild" });
            body.Add(row);

            m_Stats = new Label();
            m_Stats.AddToClassList("ages-muted");
            body.Add(m_Stats);

            Rebuild();
            body.schedule.Execute(Tick).Every(250);
        }

        IEnumerable<CustomCharacter> Targets() => targets.OfType<CustomCharacter>();

        void Each(string undo, System.Action<CustomCharacter> change)
        {
            foreach (var c in Targets())
            {
                Undo.RecordObject(c, undo);
                change(c);
                EditorUtility.SetDirty(c);
            }
            Rebuild();
        }

        void Tick()
        {
            var first = target as CustomCharacter;
            if (first == null) return;
            if (first.Model != m_Shown) Rebuild();
            m_Stats.text = string.IsNullOrEmpty(first.Status)
                ? $"Last build {first.LastBuildMilliseconds:0.0} ms · {EditorUtility.FormatBytes((long)first.LastBuildBytes)}"
                : first.Status;
        }

        /// <summary>One control per model parameter, showing the first target and writing to all.</summary>
        void Rebuild()
        {
            m_Parameters.Clear();
            var first = target as CustomCharacter;
            m_Shown = first != null ? first.Model : null;
            if (m_Shown == null) return;

            if (m_Shown.States.Count > 1)
            {
                var states = m_Shown.States.ToList();
                var field = new DropdownField("State", states, Mathf.Clamp(first.State, 0, states.Count - 1));
                field.RegisterValueChangedCallback(_ => Each("Set Character State", c => c.State = field.index));
                m_Parameters.Add(field);
            }

            foreach (var p in m_Shown.Parameters)
            {
                string name = p.name;
                var value = first.GetValue(name);
                switch (p.type)
                {
                    case AgesCustomH.AGES_CUSTOM_PARAM_BOOL:
                        var toggle = new Toggle(name) { value = value.i != 0 };
                        toggle.RegisterValueChangedCallback(e => Write(name, c => c.SetBool(name, e.newValue)));
                        m_Parameters.Add(toggle);
                        break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_ENUM:
                        var options = p.options ?? System.Array.Empty<CustomOption>();
                        if (options.Length == 0) break;
                        var labels = options.Select(o => o.name).ToList();
                        int at = System.Array.FindIndex(options, o => o.value == value.i);
                        var dropdown = new DropdownField(name, labels, Mathf.Max(0, at));
                        dropdown.RegisterValueChangedCallback(_ => Write(name, c => c.SetOption(name, options[dropdown.index].value)));
                        m_Parameters.Add(dropdown);
                        break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_SCALAR:
                        var slider = new Slider(name, p.min, p.max) { value = value.v.x, showInputField = true };
                        slider.RegisterValueChangedCallback(e => Write(name, c => c.SetFloat(name, e.newValue)));
                        m_Parameters.Add(slider);
                        break;
                    case AgesCustomH.AGES_CUSTOM_PARAM_COLOR:
                        // Stored linear; the picker works in gamma space.
                        var gamma = ((Color)value.v).gamma;
                        var color = new UnityEditor.UIElements.ColorField(name) { value = gamma };
                        color.RegisterValueChangedCallback(e => Write(name, c => c.SetColor(name, e.newValue.linear)));
                        m_Parameters.Add(color);
                        break;
                }
            }
        }

        void Write(string name, System.Action<CustomCharacter> change)
        {
            foreach (var c in Targets())
            {
                Undo.RecordObject(c, "Set " + name);
                change(c);
                EditorUtility.SetDirty(c);
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (CustomCharacter)target;
            if (c.Model == null) yield return AgesIssue.Error("No character model is assigned: assign a Character Model asset, or cook a character description to make one.", c);
            else if (!c.Model.IsCooked) yield return AgesIssue.Error($"{c.Model.name} did not compile: reimport its graph and check the Console for errors.", c.Model);
        }
    }
}
