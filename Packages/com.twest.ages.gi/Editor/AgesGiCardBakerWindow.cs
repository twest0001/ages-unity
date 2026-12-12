// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Gi.Editor
{
    /// <summary>
    /// Bakes many card sets at once: every card set of the project, and new ones for
    /// the selected GI Objects. Long runs show progress and can be cancelled.
    /// </summary>
    public sealed class AgesGiCardBakerWindow : AgesWindow
    {
        protected override string SystemName => GiSystem.Name;
        protected override string SystemPackage => GiSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.gi/Documentation~/index.md";

        StatsPanel _stats;
        ScrollView _stale;

        [AgesTool(GiSystem.Package, "GI Card Baker", Description = "Bake the capture boxes of many meshes")]
        [MenuItem("Window/AGES/Dynamic Global Illumination/Card Baker")]
        public static void Open()
        {
            var window = GetWindow<AgesGiCardBakerWindow>();
            window.titleContent = new GUIContent("GI Card Baker");
            window.minSize = new Vector2(320, 300);
        }

        protected override void BuildContent(VisualElement content)
        {
            var section = new AgesSection("Card sets", "gi-baker");
            _stats = new StatsPanel();
            section.Add(_stats);
            _stale = new ScrollView();
            _stale.style.maxHeight = 220;
            section.Add(_stale);
            content.Add(section);

            Toolbar.Add(new ToolbarButton(() => Bake(AllSets().Where(s => s.IsStale).ToList()))
                { text = "Bake Stale", tooltip = "Bake the sets whose mesh changed or that were never baked" });
            Toolbar.Add(new ToolbarButton(() => Bake(AllSets()))
                { text = "Bake All", tooltip = "Rebuild every card set of the project" });
            Toolbar.Add(new ToolbarButton(CreateForSelection)
                { text = "Create for Selection", tooltip = "Give the selected GI Objects a card set, one per mesh" });
        }

        void OnProjectChange() => Refresh();

        protected override void OnRefresh()
        {
            var sets = AllSets();
            var stale = sets.Where(s => s.IsStale).ToList();
            _stats.Set("Card sets", sets.Count.ToString());
            _stats.Set("Stale or unbaked", stale.Count.ToString());
            _stale.Clear();
            foreach (var set in stale)
            {
                var target = set;
                _stale.Add(new Button(() => EditorGUIUtility.PingObject(target)) { text = target.name });
            }
        }

        static List<AgesGICardSet> AllSets() =>
            AssetDatabase.FindAssets("t:" + nameof(AgesGICardSet))
                .Select(guid => AssetDatabase.LoadAssetAtPath<AgesGICardSet>(AssetDatabase.GUIDToAssetPath(guid)))
                .Where(set => set != null && set.mesh != null)
                .ToList();

        void Bake(List<AgesGICardSet> sets) =>
            RunSteps("Baking GI cards", sets.Count, i => AgesGICardSetEditor.Bake(sets[i]), null);

        void CreateForSelection()
        {
            var objects = Selection.gameObjects
                .SelectMany(root => root.GetComponentsInChildren<AgesGIObject>(true))
                .Where(obj => obj.cardSet == null && obj.Mesh != null)
                .Distinct()
                .ToList();
            var sets = AllSets();
            var group = AgesUndo.Group("Create GI Card Sets");
            RunSteps("Creating GI card sets", objects.Count, i =>
            {
                var obj = objects[i];
                if (obj == null) return;
                var existing = sets.FirstOrDefault(s => s.mesh == obj.Mesh && s.twoSided == obj.twoSided);
                if (existing == null)
                {
                    var created = AgesGiMenus.CreateCardSet(obj);
                    if (created != null) sets.Add(created);
                    return;
                }
                AgesUndo.Record(obj, "Assign GI Card Set");
                obj.cardSet = existing;
                AgesUndo.Changed(obj);
            }, group.Dispose);
        }

        /// <summary>One item per editor update, shown in Background Tasks, so the editor stays usable.</summary>
        void RunSteps(string title, int count, Action<int> step, Action done)
        {
            int id = Progress.Start(title);
            bool cancelled = false;
            Progress.RegisterCancelCallback(id, () => cancelled = true);
            int i = 0;
            void Tick()
            {
                try
                {
                    if (!cancelled && i < count)
                    {
                        step(i++);
                        Progress.Report(id, (float)i / count);
                        return;
                    }
                }
                catch (Exception e)
                {
                    Debug.LogException(e);
                }
                EditorApplication.update -= Tick;
                Progress.Remove(id);
                done?.Invoke();
                AssetDatabase.SaveAssets();
                if (this != null) Refresh();
            }
            EditorApplication.update += Tick;
        }
    }
}
