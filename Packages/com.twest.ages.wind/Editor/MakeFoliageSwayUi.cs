// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Wind.Editor
{
    /// <summary>Menus and shared run code for Make Foliage Sway.</summary>
    public static class MakeFoliageSwayUi
    {
        const string PrefsKey = "AGES.Wind.MakeFoliageSway";

        /// <summary>The options the menus and the window share (kept between sessions).</summary>
        public static MakeFoliageSwayOptions Options
        {
            get
            {
                var holder = new Holder { options = MakeFoliageSwayOptions.Default };
                string json = EditorPrefs.GetString(PrefsKey, "");
                if (json.Length > 0) JsonUtility.FromJsonOverwrite(json, holder);
                return holder.options;
            }
            set => EditorPrefs.SetString(PrefsKey, JsonUtility.ToJson(new Holder { options = value }));
        }

        [System.Serializable]
        sealed class Holder
        {
            public MakeFoliageSwayOptions options;
        }

        static IEnumerable<GameObject> Selected() => Selection.gameObjects.Where(g => g && g.scene.IsValid());

        /// <summary>Makes the targets sway with a progress bar and one Undo step; logs what it did.</summary>
        public static FoliageSwayReport Run(IReadOnlyList<GameObject> targets, MakeFoliageSwayOptions options)
        {
            FoliageSwayReport report;
            int task = Progress.Start("AGES: make foliage sway", null, Progress.Options.Synchronous);
            bool cancelled = false;
            Progress.RegisterCancelCallback(task, () => cancelled = true);
            try
            {
                report = MakeFoliageSway.MakeAll(targets, options, (f, text) =>
                {
                    Progress.Report(task, f, text);
                    return cancelled;
                });
            }
            finally
            {
                Progress.Remove(task);
            }
            if (report.Made > 0)
            {
                Selection.objects = report.results.Where(r => r.Ok).Select(r => (Object)r.source).ToArray();
                Debug.Log("[ages] Make Foliage Sway: " + report.Summary() + " Revert Foliage Sway undoes it.");
            }
            else Debug.Log("[ages] Make Foliage Sway: no plant meshes found in the open scenes (leaf materials that are cut out or two-sided, or plant names).");
            return report;
        }

        /// <summary>Finds every plant in the open scenes and makes it sway.</summary>
        public static FoliageSwayReport RunAll() => Run(MakeFoliageSway.FindPlants(), Options);

        [MenuItem("Tools/AGES/Wind/Make Foliage Sway", false, 100)]
        static void MakeAllPlants() => RunAll();

        [MenuItem("Tools/AGES/Wind/Revert Foliage Sway", false, 101)]
        static void RevertAllPlants() => MakeFoliageSway.Revert(MakeFoliageSway.FindMadeAll().Select(s => s.gameObject).ToList());

        [MenuItem("GameObject/AGES/Wind/Make Selected Sway In The Wind", false, 20)]
        static void MakeSelected() => Run(Selected().Where(MakeFoliageSway.CanMake).ToList(), Options);

        [MenuItem("GameObject/AGES/Wind/Make Selected Sway In The Wind", true)]
        static bool MakeSelectedValid() => Selected().Any(MakeFoliageSway.CanMake);

        [MenuItem("GameObject/AGES/Wind/Revert Selected Foliage Sway", false, 21)]
        static void RevertSelected() => MakeFoliageSway.Revert(Selected());

        [MenuItem("GameObject/AGES/Wind/Revert Selected Foliage Sway", true)]
        static bool RevertSelectedValid() => Selected().Any(g => MakeFoliageSway.FindMade(g));

        [MenuItem("CONTEXT/MeshRenderer/AGES/Make Foliage Sway")]
        static void MakeContext(MenuCommand command)
        {
            var go = ((Component)command.context).gameObject;
            Run(Selected().Append(go).Distinct().Where(MakeFoliageSway.CanMake).ToList(), Options);
        }

        [MenuItem("CONTEXT/MeshRenderer/AGES/Make Foliage Sway", true)]
        static bool MakeContextValid(MenuCommand command) => MakeFoliageSway.CanMake(((Component)command.context).gameObject);

        /// <summary>The Make Foliage Sway controls, for the window.</summary>
        public static VisualElement Build(System.Action<IEnumerable<AgesIssue>> report, System.Action changed)
        {
            var options = Options;
            var box = new Foldout { text = "Make plants sway in the wind", value = true };
            box.tooltip = "Finds plants in the open scenes and makes them move in the scene's wind with a vertex shader.";
            void Save() { Options = options; changed?.Invoke(); }

            var strength = new Slider("Strength", 0f, 3f) { value = options.strength, showInputField = true };
            strength.tooltip = "Scales the default sway of every plant. 1 is sized by each plant's height; 0 holds them still.";
            strength.RegisterValueChangedCallback(e => { options.strength = e.newValue; Save(); });
            box.Add(strength);
            var vg = new Toggle("Draw plants as ordinary meshes (leave virtual geometry)") { value = options.leaveVirtualGeometry };
            vg.tooltip = "Virtual geometry cannot bend. Plants it draws are switched off in it and draw as ordinary meshes; Revert switches it back on. Turn off only if you handle those plants yourself.";
            vg.RegisterValueChangedCallback(e => { options.leaveVirtualGeometry = e.newValue; Save(); });
            box.Add(vg);
            var wind = new Toggle("Add wind to the scene when it has none") { value = options.hookWind };
            wind.tooltip = "Adds a Wind World with a directional Wind Source when the scene has neither a Wind World nor a Cloth Wind. Plants follow the stronger of the Wind World and the Cloth Wind.";
            wind.RegisterValueChangedCallback(e => { options.hookWind = e.newValue; Save(); });
            box.Add(wind);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() =>
            {
                var r = RunAll();
                report(r.results.Where(x => !x.Ok).Select(x => AgesIssue.Warning($"{x.source.name}: {x.error}", x.source)).ToList());
                changed?.Invoke();
            }) { text = "Make all plants sway", tooltip = "Finds every plant in the open scenes and makes it sway, with one Undo step." });
            row.Add(new Button(() =>
            {
                var targets = Selected().Where(MakeFoliageSway.CanMake).ToList();
                if (targets.Count == 0) { report(new[] { AgesIssue.Warning("Select plant mesh objects in the scene first.") }); return; }
                var r = Run(targets, Options);
                report(r.results.Where(x => !x.Ok).Select(x => AgesIssue.Warning($"{x.source.name}: {x.error}", x.source)).ToList());
                changed?.Invoke();
            }) { text = "Make selected sway", tooltip = "Works on the selected mesh objects only." });
            row.Add(new Button(() =>
            {
                MakeFoliageSway.Revert(MakeFoliageSway.FindMadeAll().Select(s => s.gameObject).ToList());
                changed?.Invoke();
            }) { text = "Revert all", tooltip = "Puts every plant's original materials back and switches virtual geometry back on." });
            box.Add(row);
            return box;
        }
    }

    /// <summary>Window with the Make Foliage Sway controls and the list of plants found in the scene.</summary>
    public sealed class FoliageSwayWindow : AgesWindow
    {
        Label _list;

        [MenuItem("Window/AGES/Wind/Foliage Sway")]
        [AgesTool(WindSystem.Package, "Make Foliage Sway…", Description = "Make plants sway in the scene's wind", Order = 1)]
        public static void Open() => GetWindow<FoliageSwayWindow>().titleContent = new GUIContent("Foliage Sway");

        protected override string SystemName => WindSystem.Name;
        protected override string SystemPackage => WindSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.wind/Documentation~/index.md";

        protected override void BuildContent(VisualElement content)
        {
            content.Add(MakeFoliageSwayUi.Build(issues => Issues.Set(new List<AgesIssue>(issues)), RefreshList));
            _list = new Label { enableRichText = false };
            _list.style.whiteSpace = WhiteSpace.Normal;
            content.Add(_list);
            RefreshList();
        }

        void RefreshList()
        {
            if (_list == null) return;
            var todo = MakeFoliageSway.FindPlants();
            var done = MakeFoliageSway.FindMadeAll();
            var sb = new System.Text.StringBuilder();
            sb.AppendLine($"{todo.Count} plant{(todo.Count == 1 ? "" : "s")} found that do not sway yet; {done.Count} already sway.");
            foreach (var go in todo.Take(12)) sb.AppendLine("  " + go.name);
            if (todo.Count > 12) sb.AppendLine($"  and {todo.Count - 12} more");
            _list.text = sb.ToString();
        }

        protected override int RefreshMs => 2000;
        protected override void OnRefresh() => RefreshList();
    }

    [CustomEditor(typeof(AgesFoliageSway)), CanEditMultipleObjects]
    sealed class AgesFoliageSwayInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new HelpBox("This plant sways in the scene's wind with a vertex shader. Its materials are copies on the AGES foliage shader; Revert puts the originals back.", HelpBoxMessageType.Info));
            AddFields(body, "plant", "originalMaterials", "switchedOff", "originalMotionVectors", "originalStaticFlags");
            body.Add(new Button(() => MakeFoliageSway.Revert(targets.OfType<AgesFoliageSway>().Select(s => s.gameObject).ToList()))
            { text = "Revert to the original plant", tooltip = "Puts the original materials back, switches virtual geometry back on and removes the sway." });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (AgesFoliageSway)target;
            if (!MakeFoliageSway.SceneHasWind())
                yield return AgesIssue.Warning("The scene has no Wind World and no Cloth Wind, so this plant has no wind to follow.", s)
                    .WithFix("Add a Wind World with a Wind Source", () => { MakeFoliageSway.AddWind(); Revalidate(); });
        }
    }
}
