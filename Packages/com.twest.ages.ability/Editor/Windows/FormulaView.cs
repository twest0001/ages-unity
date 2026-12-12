// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    /// <summary>The formula text with live compile, position of the error, and a try-it panel.</summary>
    sealed class FormulaView : VisualElement
    {
        readonly SerializedObject _object;
        readonly StatusChip _chip = new StatusChip();
        readonly Label _message = new Label();
        readonly VisualElement _values = new VisualElement();
        readonly Label _result = new Label();
        readonly Dictionary<string, float> _inputs = new Dictionary<string, float>();
        readonly TextField _text = new TextField { multiline = true };
        Formula _formula;
        string _shape;

        public FormulaView(SerializedObject calc)
        {
            _object = calc;
            _text.AddToClassList("ages-code");
            _text.style.minHeight = 70;
            _text.style.whiteSpace = WhiteSpace.Normal;
            _text.BindProperty(calc.FindProperty("formula"));
            Add(_text);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(_chip);
            _message.AddToClassList("ages-grow");
            _message.AddToClassList("ages-wrap-text");
            row.Add(_message);
            Add(row);
            var help = new Foldout { text = "Syntax", value = false };
            help.Add(new Label(
                "Source.X  Target.X  Base(Target.X)  Bonus(Source.X)  Snapshot(Source.X)\n" +
                "Level  Stacks  AbilityLevel  Duration  Period  Meta  Random()\n" +
                "SetByCaller(\"Tag\")  Curve(\"Row\", x)  HasTag(Source|Target|Spec, \"Tag\")\n" +
                "+ - * /  comparisons  and or not  if(c, a, b)  min max clamp lerp abs floor ceil round sqrt pow\n" +
                "Execution and meta rules: lines like  Mod(Health, Add) = -Meta   (# starts a comment)"));
            Add(help);
            var tryIt = new Foldout { text = "Try values", value = true, viewDataKey = "ages.ability.formula.try" };
            tryIt.Add(_values);
            tryIt.Add(_result);
            Add(tryIt);
            _text.RegisterValueChangedCallback(_ => Compile());
            this.TrackPropertyValue(calc.FindProperty("purpose"), _ => Compile());
            Compile();
        }

        void Compile()
        {
            if (_object.targetObject == null) return;
            var calc = (CalcFormula)_object.targetObject;
            _formula = null;
            try
            {
                _formula = calc.Parse();
                if (_formula == null)
                {
                    _chip.Set(AgesStatus.Off, "Native");
                    _message.text = $"Computed by the [NativeCalc(\"{calc.nativeName}\")] method.";
                }
                else
                {
                    var compiled = _formula.Compile();
                    _chip.Set(AgesStatus.Ok, "Compiles");
                    _message.text = _formula.Describe(compiled);
                }
            }
            catch (Exception e)
            {
                _chip.Set(AgesStatus.Error, "Error");
                _message.text = e.Message;
            }
            Values(calc);
        }

        void Values(CalcFormula calc)
        {
            var names = new List<string>();
            if (_formula != null)
            {
                names.AddRange(_formula.Captures.Select(c => c.ToString()));
                names.AddRange(new[] { "Level", "Stacks", "AbilityLevel", "Meta", "SetByCaller" });
            }
            string shape = string.Join("|", names);
            if (shape != _shape)
            {
                _shape = shape;
                _values.Clear();
                foreach (var name in names)
                {
                    if (!_inputs.ContainsKey(name)) _inputs[name] = name == "Level" || name == "Stacks" || name == "AbilityLevel" ? 1 : 10;
                    var field = new FloatField(name) { value = _inputs[name] };
                    field.AddToClassList(FloatField.alignedFieldUssClassName);
                    field.RegisterValueChangedCallback(e =>
                    {
                        _inputs[name] = e.newValue;
                        Evaluate(calc);
                    });
                    _values.Add(field);
                }
            }
            Evaluate(calc);
        }

        void Evaluate(CalcFormula calc)
        {
            if (_formula == null)
            {
                _result.text = "";
                return;
            }
            var rows = new Dictionary<uint, AnimationCurve>();
            foreach (var table in calc.curves.Where(t => t != null))
                foreach (var row in table.rows) rows[AgesName.Id(row.name)] = row.curve;
            float Value(string name) => _inputs.TryGetValue(name, out var v) ? v : 0;
            var inputs = new Formula.Inputs
            {
                Capture = c => Value(c.ToString()),
                SetByCaller = _ => Value("SetByCaller"),
                Input = slot =>
                    slot == AgesAbilityCalcH.AGES_AB_IN_LEVEL ? Value("Level") :
                    slot == AgesAbilityCalcH.AGES_AB_IN_STACKS ? Value("Stacks") :
                    slot == AgesAbilityCalcH.AGES_AB_IN_ABILITY_LEVEL ? Value("AbilityLevel") :
                    slot == AgesAbilityCalcH.AGES_AB_IN_META ? Value("Meta") : 0,
                Curve = (row, x) => rows.TryGetValue(row, out var curve) ? curve.Evaluate(x) : x,
            };
            if (calc.purpose == CalcPurpose.Execution || calc.purpose == CalcPurpose.MetaRule)
                _result.text = string.Join("\n", _formula.EvaluateMods(inputs)
                    .Select(m => $"{m.attribute}  {(ModOp)m.op}  {m.magnitude:0.####}"));
            else if (calc.purpose == CalcPurpose.CanApply)
                _result.text = _formula.Evaluate(inputs) != 0 ? "Result: applies" : "Result: blocked";
            else _result.text = $"Result: {_formula.Evaluate(inputs):0.####}";
        }
    }
}
