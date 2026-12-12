// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Cloth.EditorTools
{
    /// <summary>Menus, the window section and the inspector for Make Cloth.</summary>
    public static class MakeClothUi
    {
        const string PrefsKey = "AGES.Cloth.MakeCloth";

        /// <summary>The options the menus and the window share (kept between sessions).</summary>
        public static MakeClothOptions Options
        {
            get
            {
                var holder = new Holder { options = MakeClothOptions.Default };
                string json = EditorPrefs.GetString(PrefsKey, "");
                if (json.Length > 0) JsonUtility.FromJsonOverwrite(json, holder);
                return holder.options;
            }
            set => EditorPrefs.SetString(PrefsKey, JsonUtility.ToJson(new Holder { options = value }));
        }

        // JsonUtility cannot serialize a bare struct reliably, so it goes through a holder.
        [System.Serializable]
        sealed class Holder
        {
            public MakeClothOptions options;
        }

        static IEnumerable<GameObject> Selected() => Selection.gameObjects.Where(g => g && g.scene.IsValid());

        /// <summary>Makes the targets into cloth with a progress bar and one Undo step; returns the results.</summary>
        public static List<MakeClothResult> Run(IReadOnlyList<GameObject> targets, MakeClothOptions options)
        {
            List<MakeClothResult> results;
            int task = Progress.Start("AGES: make cloth", null, Progress.Options.Synchronous);
            bool cancelled = false;
            Progress.RegisterCancelCallback(task, () => cancelled = true);
            try
            {
                results = MakeCloth.MakeAll(targets, options, (f, text) =>
                {
                    Progress.Report(task, f, text);
                    return cancelled;
                });
            }
            finally
            {
                Progress.Remove(task);
            }
            var made = results.Where(r => r.Ok).ToList();
            if (made.Count > 0)
            {
                Selection.objects = made.Select(r => (Object)r.clothObject).ToArray();
                Debug.Log($"[ages] Made {made.Count} object(s) into cloth ({made.Sum(r => r.vertices)} sim vertices for {made.Sum(r => r.renderVertices)} mesh vertices, " +
                          $"{made.Sum(r => r.pinned)} pinned). Press Play to see them move; Revert Selected To Static Mesh undoes it.");
            }
            return results;
        }

        [MenuItem("GameObject/AGES/Cloth/Make Selected Into Cloth", false, 20)]
        static void MakeSelected() => Run(MakeCloth.Targets(Selected()), Options);

        [MenuItem("GameObject/AGES/Cloth/Make Selected Into Cloth", true)]
        static bool MakeSelectedValid() => MakeCloth.Targets(Selected()).Count > 0;

        [MenuItem("GameObject/AGES/Cloth/Revert Selected To Static Mesh", false, 21)]
        static void RevertSelected() => MakeCloth.Revert(Selected());

        [MenuItem("GameObject/AGES/Cloth/Revert Selected To Static Mesh", true)]
        static bool RevertSelectedValid() => Selected().Any(g => MakeCloth.FindMade(g));

        [MenuItem("CONTEXT/MeshRenderer/AGES/Make Cloth")]
        static void MakeContext(MenuCommand command)
        {
            var go = ((Component)command.context).gameObject;
            var targets = MakeCloth.Targets(Selected().Append(go));
            Run(targets, Options);
        }

        [MenuItem("CONTEXT/MeshRenderer/AGES/Make Cloth", true)]
        static bool MakeContextValid(MenuCommand command) => MakeCloth.CanMake(((Component)command.context).gameObject);

        [MenuItem("CONTEXT/AgesMadeCloth/AGES/Revert To Static Mesh")]
        static void RevertContext(MenuCommand command) => MakeCloth.Revert(new[] { ((Component)command.context).gameObject });

        /// <summary>The Make Cloth controls, for the cloth window.</summary>
        public static VisualElement Build(System.Action<IEnumerable<AgesIssue>> report)
        {
            var options = Options;
            var box = new Foldout { text = "Make cloth from ordinary meshes", value = true };
            box.tooltip = "Turns plain MeshRenderer objects (curtains, banners, flags) into simulated cloth in one click.";
            void Save() => Options = options;

            var top = new Toggle("Pin the top edge") { value = options.pinTop, tooltip = "Pin the vertices along the top of the mesh so it hangs from them." };
            top.RegisterValueChangedCallback(e => { options.pinTop = e.newValue; Save(); });
            box.Add(top);
            var band = new Slider("Pin height band", 0f, 0.5f) { value = options.pinBand, showInputField = true };
            band.tooltip = "How much of the object's height is pinned along the top, as a fraction. At least one row of vertices is always pinned.";
            band.RegisterValueChangedCallback(e => { options.pinBand = e.newValue; Save(); });
            box.Add(band);
            var nearToggle = new Toggle("Pin where it touches geometry") { value = options.pinNearGeometry };
            nearToggle.tooltip = "Also pin vertices that touch or sit very near other meshes in the scene, like poles and arches (floors are ignored).";
            nearToggle.RegisterValueChangedCallback(e => { options.pinNearGeometry = e.newValue; Save(); });
            box.Add(nearToggle);
            var near = new Slider("Touch distance (m)", 0f, 0.3f) { value = options.nearDistance, showInputField = true };
            near.RegisterValueChangedCallback(e => { options.nearDistance = e.newValue; Save(); });
            box.Add(near);
            var colliders = new Toggle("Add colliders from nearby geometry") { value = options.autoColliders };
            colliders.tooltip = "Fits capsules (columns) and boxes (walls, arches) to the geometry around each cloth, so wind cannot push it through. They are added to a 'Cloth Colliders' object.";
            colliders.RegisterValueChangedCallback(e => { options.autoColliders = e.newValue; Save(); });
            box.Add(colliders);
            var margin = new Slider("Collider margin (m)", 0f, 1f) { value = options.colliderMargin, showInputField = true };
            margin.tooltip = "How far around the cloth's bounds geometry becomes a collider.";
            margin.RegisterValueChangedCallback(e => { options.colliderMargin = e.newValue; Save(); });
            box.Add(margin);
            var reduce = new Toggle("Reduce the simulation mesh") { value = !options.fullResolution };
            reduce.tooltip = "Simulates a coarser copy of the mesh (about one vertex per 12 cm, within the maximum below) and moves the full mesh with it. Off: simulate every vertex, which is slow for finely modelled pieces.";
            var maxVerts = new IntegerField("Max sim vertices per piece") { value = options.maxSimVertices > 0 ? options.maxSimVertices : ClothDecimator.DefaultMaxVertices };
            maxVerts.tooltip = "The most simulation vertices one piece gets. A few hundred to about 1000 keeps a curtain soft and cheap.";
            maxVerts.SetEnabled(!options.fullResolution);
            var budget = new Label { enableRichText = false };
            budget.style.whiteSpace = WhiteSpace.Normal;
            void RefreshBudget()
            {
                var targets = MakeCloth.Targets(Selected());
                if (targets.Count == 0) { budget.text = "Select mesh objects to see how many simulation vertices they get."; return; }
                int sim = 0, full = 0;
                var lines = new System.Text.StringBuilder();
                for (int i = 0; i < targets.Count; i++)
                {
                    var (a, b) = MakeCloth.Estimate(targets[i], options);
                    sim += a; full += b;
                    if (i < 8) lines.AppendLine($"{targets[i].name}: {a:N0} simulated of {b:N0} mesh vertices");
                }
                if (targets.Count > 8) lines.AppendLine($"and {targets.Count - 8} more");
                lines.Append($"Total: {sim:N0} simulated vertices for {targets.Count} piece{(targets.Count == 1 ? "" : "s")} ({sim / (float)targets.Count:N0} each)");
                budget.text = lines.ToString();
            }
            reduce.RegisterValueChangedCallback(e => { options.fullResolution = !e.newValue; maxVerts.SetEnabled(e.newValue); Save(); RefreshBudget(); });
            maxVerts.RegisterValueChangedCallback(e => { options.maxSimVertices = Mathf.Max(ClothDecimator.MinVertices, e.newValue); Save(); RefreshBudget(); });
            box.Add(reduce);
            box.Add(maxVerts);
            box.Add(budget);
            box.RegisterCallback<AttachToPanelEvent>(_ => { Selection.selectionChanged += RefreshBudget; RefreshBudget(); });
            box.RegisterCallback<DetachFromPanelEvent>(_ => Selection.selectionChanged -= RefreshBudget);
            var both = new Toggle("Render both sides") { value = !options.singleSided };
            both.tooltip = "Draws the cloth from both sides, with the back lit correctly. A single-sided material gets a copy with Render Face set to Both, saved next to the cloth data. Off: keep the materials as they are.";
            both.RegisterValueChangedCallback(e => { options.singleSided = !e.newValue; Save(); });
            box.Add(both);
            var auto = new Toggle("Pick settings by size") { value = options.autoPreset };
            auto.tooltip = "Tall and wide: curtain. Tall and narrow: banner. Small: flag. Off: use the preset below.";
            var preset = new EnumField("Preset", options.preset) { tooltip = "Used when 'Pick settings by size' is off." };
            preset.SetEnabled(!options.autoPreset);
            auto.RegisterValueChangedCallback(e => { options.autoPreset = e.newValue; preset.SetEnabled(!e.newValue); Save(); });
            preset.RegisterValueChangedCallback(e => { options.preset = (ClothPreset)e.newValue; Save(); });
            box.Add(auto);
            box.Add(preset);
            var wind = new Toggle("Add wind to the scene") { value = options.hookWind };
            wind.tooltip = "Adds a Cloth Wind when the scene has none; it follows the wind system's directional source when that is installed.";
            wind.RegisterValueChangedCallback(e => { options.hookWind = e.newValue; Save(); });
            box.Add(wind);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() =>
            {
                var targets = MakeCloth.Targets(Selected());
                if (targets.Count == 0)
                {
                    report(new[] { AgesIssue.Warning("Select mesh objects in the scene first (or press 'Select fabrics').") });
                    return;
                }
                var results = Run(targets, Options);
                report(results.Where(r => !r.Ok).Select(r => AgesIssue.Warning($"{r.source.name}: {r.error}", r.source)).ToList());
            }) { text = "Make selected into cloth", tooltip = "Works on every selected object, with one Undo step." });
            row.Add(new Button(() =>
            {
                var found = MakeCloth.FindFabrics();
                Selection.objects = found.Cast<Object>().ToArray();
                if (found.Count == 0) report(new[] { AgesIssue.Warning("No mesh with a curtain, fabric, cloth, banner or flag name or material in the open scenes.") });
            }) { text = "Select fabrics", tooltip = "Selects mesh objects in the open scenes whose name or material says curtain, fabric, cloth, banner, flag, drape or similar." });
            row.Add(new Button(() => MakeCloth.Revert(Selected())) { text = "Revert to static mesh", tooltip = "Puts the original mesh back for the selected cloth objects." });
            box.Add(row);
            return box;
        }
    }

    [CustomEditor(typeof(AgesMadeCloth))]
    sealed class AgesMadeClothInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new HelpBox("Made from an ordinary mesh by Make Cloth. The original renderer is switched off; this object draws the cloth.", HelpBoxMessageType.Info));
            AddFields(body);
            body.Add(new Button(() => MakeCloth.Revert(targets.OfType<AgesMadeCloth>().Select(m => m.gameObject).ToList()))
            { text = "Revert to static mesh", tooltip = "Switch the original mesh back on and remove this cloth object." });
        }
    }
}
