// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Envq.EditorTools
{
    [CustomEditor(typeof(AgesQueryTester))]
    public sealed class QueryTesterEditor : AgesInspector
    {
        // Rows shown in the inspector: the best items, then the first filtered ones.
        const int Rows = 20;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var tester = (AgesQueryTester)target;
            var summary = new HelpBox("", HelpBoxMessageType.Info);
            var table = new Label { selection = { isSelectable = true } };
            table.style.whiteSpace = WhiteSpace.Pre;
            body.Add(new Button(() => { tester.Run(); SceneView.RepaintAll(); }) { text = "Run now" });
            body.Add(summary);
            var section = new AgesSection("Items", "Ages.Envq.Tester.Items", false);
            section.Add(table);
            body.Add(section);

            body.schedule.Execute(() =>
            {
                if (tester == null) return;
                summary.text = tester.Summary;
                table.text = Table(tester);
            }).Every(250);
        }

        static string Table(AgesQueryTester tester)
        {
            if (tester.query == null || tester.Items.Count == 0) return "No items.";
            var text = new StringBuilder("score  per-test values (weighted)\n");
            foreach (var item in tester.Items.OrderByDescending(i => i.valid).ThenByDescending(i => i.score).Take(Rows))
            {
                text.Append(item.valid ? item.score.ToString("0.00") : "fail");
                for (int t = 0; t < item.raw.Length; t++)
                {
                    // The library reports a skipped test as -FLT_MAX.
                    string raw = item.raw[t] <= -float.MaxValue ? "-" : item.raw[t].ToString("0.##");
                    text.Append($"   {raw} ({item.weighted[t]:0.##}){(item.failedTest == t ? "!" : "")}");
                }
                text.Append('\n');
            }
            return text.ToString();
        }

        [MenuItem("GameObject/AGES/Environment Queries/Query Tester", false, 10)]
        static void CreateTester(MenuCommand command) => Create<AgesQueryTester>("Query Tester", command);

        [MenuItem("GameObject/AGES/Environment Queries/Query World", false, 11)]
        static void CreateWorld(MenuCommand command) => Create<AgesQueryWorld>("Query World", command);

        static void Create<T>(string name, MenuCommand command) where T : Component
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<T>();
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
        }
    }
}
