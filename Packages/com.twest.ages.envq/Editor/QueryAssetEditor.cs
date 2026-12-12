// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Envq.EditorTools
{
    /// <summary>Options as cards: a generator with a type picker and a list of tests.</summary>
    [CustomEditor(typeof(AgesEnvQuery))]
    public sealed class QueryAssetEditor : AgesInspector
    {
        // An id no asset hashes to in practice: validation registers here and removes it again.
        const ulong ScratchId = ulong.MaxValue - 1;

        VisualElement _options;

        AgesEnvQuery Query => (AgesEnvQuery)target;

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("maxItems"));
            _options = new VisualElement();
            body.Add(_options);
            body.Add(new Button(() => Change("Add Option", q => q.options.Add(
                    new EnvqOption($"Option {q.options.Count + 1}", new SimpleGridGenerator(), new DistanceTest()))))
                { text = "Add option", tooltip = "Options are tried in order until one keeps an item." });
            body.Add(new Button(CheckWithLibrary) { text = "Check with the library" });
            Rebuild();
            Undo.undoRedoPerformed += Rebuild;
            body.RegisterCallback<DetachFromPanelEvent>(_ => Undo.undoRedoPerformed -= Rebuild);
        }

        void Change(string name, Action<AgesEnvQuery> change)
        {
            serializedObject.ApplyModifiedProperties();
            Undo.RegisterCompleteObjectUndo(Query, name);
            change(Query);
            Query.MarkDirty();
            EditorUtility.SetDirty(Query);
            serializedObject.Update();
            Rebuild();
            Revalidate();
        }

        void Rebuild()
        {
            if (_options == null || target == null) return;
            _options.Clear();
            serializedObject.Update();
            var options = serializedObject.FindProperty("options");
            for (int i = 0; i < options.arraySize; i++) _options.Add(Option(options.GetArrayElementAtIndex(i), i, options.arraySize));
            _options.Bind(serializedObject);
        }

        VisualElement Option(SerializedProperty option, int index, int count)
        {
            var card = new AgesCard();
            var header = new VisualElement();
            header.AddToClassList("ages-row");
            var name = new TextField { bindingPath = option.FindPropertyRelative("name").propertyPath };
            name.AddToClassList("ages-grow");
            header.Add(name);
            var up = new Button(() => Change("Move Option", q => Swap(q.options, index, index - 1))) { text = "↑" };
            up.SetEnabled(index > 0);
            header.Add(up);
            var down = new Button(() => Change("Move Option", q => Swap(q.options, index, index + 1))) { text = "↓" };
            down.SetEnabled(index < count - 1);
            header.Add(down);
            header.Add(new Button(() => Change("Remove Option", q => q.options.RemoveAt(index))) { text = "✕", tooltip = "Remove the option" });
            card.Add(header);

            var generator = option.FindPropertyRelative("generator");
            var current = generator.managedReferenceValue;
            var pick = new Button
            {
                text = "Generator: " + (current == null ? "(pick one)" : ObjectNames.NicifyVariableName(current.GetType().Name)),
            };
            pick.clicked += () =>
            {
                var entries = TypeCache.GetTypesDerivedFrom<EnvqGenerator>()
                    .Where(t => !t.IsAbstract)
                    .OrderBy(t => t.Name)
                    .Select(t => new AgesDropdown.Entry { Path = ObjectNames.NicifyVariableName(t.Name), Payload = t });
                AgesDropdown.Show(pick, "Generator", entries, o => Change("Set Generator",
                    q => q.options[index].generator = (EnvqGenerator)Activator.CreateInstance((Type)o)));
            };
            card.Add(pick);
            if (current != null) card.Add(Generator(generator));
            card.Add(new ManagedReferenceList(option.FindPropertyRelative("tests"), typeof(EnvqTest), "Tests"));
            return card;
        }

        // Every field of the generator; a composite's children get their own type picker.
        VisualElement Generator(SerializedProperty generator)
        {
            var box = new VisualElement();
            var end = generator.GetEndProperty();
            var child = generator.Copy();
            bool enter = true;
            while (child.NextVisible(enter) && !SerializedProperty.EqualContents(child, end))
            {
                enter = false;
                if (child.name == "children" && generator.managedReferenceValue is CompositeGenerator)
                    box.Add(new ManagedReferenceList(child.Copy(), typeof(EnvqGenerator), "Generators"));
                else
                    box.Add(new PropertyField(child.Copy()));
            }
            return box;
        }

        static void Swap<T>(List<T> list, int a, int b) => (list[a], list[b]) = (list[b], list[a]);

        protected override IEnumerable<AgesIssue> Validate(Object target) => Problems((AgesEnvQuery)target);

        /// <summary>Authoring mistakes that can be seen without the native library.</summary>
        public static List<AgesIssue> Problems(AgesEnvQuery query)
        {
            var issues = new List<AgesIssue>();
            if (query.options.Count == 0) issues.Add(AgesIssue.Warning("Add at least one option: press + in the Options list and choose a generator.", query));
            if (query.options.Count > AgesEnvqDefsH.AGES_ENVQ_MAX_OPTIONS)
                issues.Add(AgesIssue.Error($"At most {AgesEnvqDefsH.AGES_ENVQ_MAX_OPTIONS} options.", query)
                    .WithFix($"Keep the first {AgesEnvqDefsH.AGES_ENVQ_MAX_OPTIONS}", () => AgesUndo.Modify(query, "Trim query options", () => query.options.RemoveRange((int)AgesEnvqDefsH.AGES_ENVQ_MAX_OPTIONS, query.options.Count - (int)AgesEnvqDefsH.AGES_ENVQ_MAX_OPTIONS))));
            int tests = 0;
            foreach (var option in query.options)
            {
                if (option.generator == null)
                {
                    issues.Add(AgesIssue.Warning($"{option.name}: pick a generator in the option.", query));
                    continue;
                }
                foreach (var p in option.generator.Problems())
                    issues.Add(AgesIssue.Warning($"{option.name}: {p}", query));
                foreach (var test in option.tests)
                {
                    if (test == null) { issues.Add(AgesIssue.Error($"{option.name}: a test has no type: choose a test type or remove the test.", query)); continue; }
                    if (!test.enabled) continue;
                    tests++;
                    string label = $"{option.name}, {ObjectNames.NicifyVariableName(test.GetType().Name)}";
                    if (test.ItemTypes != null && Array.IndexOf(test.ItemTypes, option.generator.ItemType) < 0)
                        issues.Add(AgesIssue.Error($"{label}: does not accept {option.generator.ItemType} items: remove the test or change the option's generator.", query));
                    foreach (var p in test.Problems()) issues.Add(AgesIssue.Warning($"{label}: {p}", query));
                }
            }
            if (tests > AgesEnvqDefsH.AGES_ENVQ_MAX_TESTS)
                issues.Add(AgesIssue.Error($"At most {AgesEnvqDefsH.AGES_ENVQ_MAX_TESTS} tests in one query: remove or disable some tests.", query));
            return issues;
        }

        // The library's own validation, on a scratch id so that running queries are left alone.
        unsafe void CheckWithLibrary()
        {
            try
            {
                Envq.Open();
                Envq.Handle.Complete();
                var cooked = Query.Cook();
                int r = cooked.Register(Envq.Handle.Context, ref Envq.Handle.Api, ScratchId);
                if (r >= 0) Envq.Handle.Api.template_unregister(Envq.Handle.Context, ScratchId);
                if (r >= 0) Debug.Log($"[ages] {Query.name}: the library accepts this query.", Query);
                else Debug.LogError($"[ages] {Query.name}: the library rejects this query: {AgesCore.ResultName(r)}", Query);
            }
            catch (Exception e) { Debug.LogException(e, Query); }
        }
    }
}
