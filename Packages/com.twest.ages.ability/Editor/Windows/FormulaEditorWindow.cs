// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    [AgesCapture(720, 520)]
    public sealed class FormulaEditorWindow : AgesWindow
    {
        [SerializeField] CalcFormula formula;
        VisualElement _body;

        protected override string SystemName => "ability";
        protected override string SystemPackage => "com.twest.ages.ability";
        protected override string DocsUrl => AbilityDocs.Formulas;

        [MenuItem("Window/AGES/Abilities/Formula Editor", priority = 30)]
        [AgesTool("com.twest.ages.ability", "Formula Editor", Description = "Write and try magnitude and execution formulas.", Order = 30)]
        public static void Open() => Open(Selection.activeObject as CalcFormula);

        public static void Open(CalcFormula target)
        {
            var window = GetWindow<FormulaEditorWindow>();
            if (target != null) window.formula = target;
            window.Show();
            window.Rebuild();
        }

        void OnEnable() => titleContent = new GUIContent("Formula Editor", AbilityDocs.Icon("CalcFormula"));

        protected override void BuildContent(VisualElement content)
        {
            var pick = new ObjectField("Formula") { objectType = typeof(CalcFormula), allowSceneObjects = false };
            if (formula == null) formula = AbilityProject.Find<CalcFormula>().FirstOrDefault();
            pick.value = formula;
            pick.RegisterValueChangedCallback(e =>
            {
                formula = e.newValue as CalcFormula;
                Rebuild();
            });
            content.Add(pick);
            _body = new ScrollView();
            _body.style.flexGrow = 1;
            content.Add(_body);
            Rebuild();
        }

        void Rebuild()
        {
            if (_body == null) return;
            _body.Clear();
            if (formula == null)
            {
                var empty = new Label("No formula selected. Create one: Assets > Create > AGES > Abilities > Calc Formula.");
                empty.AddToClassList("ages-muted");
                empty.AddToClassList("ages-wrap-text");
                _body.Add(empty);
                return;
            }
            var so = new SerializedObject(formula);
            var purpose = new UnityEditor.UIElements.PropertyField(so.FindProperty("purpose"));
            purpose.Bind(so);
            _body.Add(purpose);
            _body.Add(new FormulaView(so));
            var curves = new UnityEditor.UIElements.PropertyField(so.FindProperty("curves"));
            curves.Bind(so);
            _body.Add(curves);
        }

        void OnSelectionChange()
        {
            if (Selection.activeObject is CalcFormula picked && picked != formula)
            {
                formula = picked;
                rootVisualElement.Q<ObjectField>()?.SetValueWithoutNotify(picked);
                Rebuild();
            }
        }
    }
}
