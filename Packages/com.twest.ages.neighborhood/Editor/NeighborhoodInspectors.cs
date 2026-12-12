// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Neighborhood.Editor
{
    /// <summary>Inspector of the generator: settings, integrations, Generate and Clear, and what was built.</summary>
    [CustomEditor(typeof(NeighborhoodGenerator)), CanEditMultipleObjects]
    public sealed class NeighborhoodGeneratorInspector : AgesInspector
    {
        Label _summary;

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("kit"));
            body.Add(Field("settings"));
            var integrations = new AgesSection("Integrations", "neighborhood.integrations", false);
            integrations.Add(Field("streamLots"));
            integrations.Add(Field("streamLayer"));
            integrations.Add(Field("yardGraph"));
            var note = new Label($"World Streaming: {(NeighborhoodHooks.StreamingAvailable ? "installed" : "not installed")}. Procedural Graph: {(NeighborhoodHooks.ProceduralAvailable ? "installed" : "not installed")}.");
            note.AddToClassList("ages-muted");
            integrations.Add(note);
            body.Add(integrations);
            body.Add(Field("generateOnStart"));

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var gen = new Button(() => Each(g => NeighborhoodActions.Generate(g))) { text = "Generate", tooltip = "Clear and build the neighborhood from the settings. One Undo step." };
            gen.AddToClassList("ages-primary");
            row.Add(gen);
            row.Add(new Button(() => Each(NeighborhoodActions.ClearWithUndo)) { text = "Clear", tooltip = "Remove everything that was built." });
            row.Add(new Button(() => Each(g => g.settings.seed = Random.Range(1, 100000), true)) { text = "New seed", tooltip = "Pick another random seed (press Generate to see it)." });
            body.Add(row);
            _summary = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            _summary.AddToClassList("ages-muted");
            body.Add(_summary);
            body.schedule.Execute(UpdateSummary).Every(700);
            UpdateSummary();
        }

        void Each(System.Action<NeighborhoodGenerator> action, bool record = false)
        {
            foreach (var g in targets.OfType<NeighborhoodGenerator>())
            {
                if (record) Undo.RecordObject(g, "Change neighborhood");
                action(g);
                EditorUtility.SetDirty(g);
            }
            serializedObject.Update();
            UpdateSummary();
            Revalidate();
        }

        void UpdateSummary()
        {
            if (_summary == null || target == null) return;
            var g = (NeighborhoodGenerator)target;
            var plan = g.Plan();
            int lots = g.GetComponentsInChildren<Lot>(true).Length;
            _summary.text = $"Plan: {plan.lots.Count} lots, {plan.poles.Count} poles on {plan.roads.Count} street(s). Built: {lots} lots. {NeighborhoodActions.SocketSummary(g.gameObject)}";
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var g = (NeighborhoodGenerator)target;
            var s = g.settings;
            if (s.lotWidth.y < s.lotWidth.x)
                yield return AgesIssue.Warning("The widest lot is narrower than the narrowest lot.", g).At("settings")
                    .WithFix("Swap them", () => AgesUndo.Modify(g, "Fix lot width", () => s.lotWidth = new Vector2(s.lotWidth.y, s.lotWidth.x)));
            if (s.lotDepth < s.setback.y + 8f)
                yield return AgesIssue.Warning("The lots are shallow for the largest setback: houses will be squeezed.", g).At("settings")
                    .WithFix("Deepen the lots", () => AgesUndo.Modify(g, "Fix lot depth", () => s.lotDepth = Mathf.Max(s.lotDepth, s.setback.y + 14f)));
            if (g.kit == null)
                yield return AgesIssue.Info("No house kit: the neighborhood is built from simple boxes in default colors. Create a kit to choose parts and colors.", g).At("kit")
                    .WithFix("Create a kit", () => AgesUndo.Modify(g, "Create kit", () => g.kit = NeighborhoodActions.CreateKitAsset()));
            if (g.streamLots && !NeighborhoodHooks.StreamingAvailable)
                yield return AgesIssue.Info("AGES World Streaming is not installed, so lots are not marked as streaming units. Install it from the AGES Hub.", g).At("streamLots");
            if (g.yardGraph != null && !NeighborhoodHooks.ProceduralAvailable)
                yield return AgesIssue.Warning("A yard graph is set but AGES Procedural Graph is not installed.", g).At("yardGraph");
        }
    }

    /// <summary>Inspector of one house: the spec, Rebuild, and the sockets it has.</summary>
    [CustomEditor(typeof(HouseAuthoring)), CanEditMultipleObjects]
    public sealed class HouseAuthoringInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("kit"));
            body.Add(Field("spec"));
            body.Add(Field("buildOnStart"));
            var summary = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            summary.AddToClassList("ages-muted");
            var rebuild = new Button(() =>
            {
                foreach (var h in targets.OfType<HouseAuthoring>()) NeighborhoodActions.Rebuild(h);
                Revalidate();
            }) { text = "Rebuild", tooltip = "Build the house again from the spec. One Undo step." };
            rebuild.AddToClassList("ages-primary");
            var random = new Button(() =>
            {
                foreach (var h in targets.OfType<HouseAuthoring>())
                {
                    Undo.RecordObject(h, "Random house");
                    h.spec = HouseSpec.Random(new System.Random(Random.Range(1, int.MaxValue)), 14f, 12f, (h.kit != null ? h.kit : HouseKit.Default).moduleWidth, new Vector2Int(1, 2), 0.5f);
                    NeighborhoodActions.Rebuild(h);
                }
                serializedObject.Update();
                Revalidate();
            }) { text = "Random house", tooltip = "Pick a random spec and rebuild." };
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(rebuild); row.Add(random);
            body.Add(row);
            body.Add(summary);
            void Update()
            {
                if (target == null) return;
                var h = (HouseAuthoring)target;
                summary.text = $"{h.WindowCount} windows, {h.DoorCount} doors. {NeighborhoodActions.SocketSummary(h.gameObject)}";
            }
            body.schedule.Execute(Update).Every(700);
            Update();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var h = (HouseAuthoring)target;
            if (h.transform.childCount == 0)
                yield return AgesIssue.Info("The house is not built yet.", h)
                    .WithFix("Build it", () => NeighborhoodActions.Rebuild(h));
            else if (h.Sockets().Count == 0)
                yield return AgesIssue.Warning("The house has no sockets (it may have been built before this version).", h)
                    .WithFix("Rebuild", () => NeighborhoodActions.Rebuild(h));
        }
    }

    /// <summary>Read-only facts about a lot.</summary>
    [CustomEditor(typeof(Lot)), CanEditMultipleObjects]
    public sealed class LotInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var l = new Label { style = { whiteSpace = WhiteSpace.Normal } };
            l.AddToClassList("ages-muted");
            l.text = NeighborhoodActions.SocketSummary(((Lot)target).gameObject);
            body.Add(l);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var l = (Lot)target;
            if (l.house == null)
                yield return AgesIssue.Info("This lot has no house reference (it may be a manually placed lot).", l);
        }
    }

    /// <summary>Inspector of the kit: parts, sizes, colors, and a check of the prefab fit.</summary>
    [CustomEditor(typeof(HouseKit)), CanEditMultipleObjects]
    public sealed class HouseKitInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var k = (HouseKit)target;
            if (k.wallColors == null || k.wallColors.Length == 0)
                yield return AgesIssue.Warning("No wall colors: houses will be white.", k).At("wallColors")
                    .WithFix("Add a color", () => AgesUndo.Modify(k, "Add wall color", () => k.wallColors = new[] { new Color(0.93f, 0.9f, 0.82f) }));
            if (k.roofColors == null || k.roofColors.Length == 0)
                yield return AgesIssue.Warning("No roof colors: roofs will be white.", k).At("roofColors")
                    .WithFix("Add a color", () => AgesUndo.Modify(k, "Add roof color", () => k.roofColors = new[] { new Color(0.35f, 0.25f, 0.22f) }));
            foreach (var (label, prefab, width, height) in new[]
            {
                ("Wall prefab", k.wallPrefab, k.moduleWidth, k.floorHeight), ("Window prefab", k.windowPrefab, k.moduleWidth, k.floorHeight),
                ("Door prefab", k.doorPrefab, k.moduleWidth, k.floorHeight), ("Garage prefab", k.garagePrefab, k.moduleWidth * 2f, k.floorHeight),
            })
            {
                if (prefab == null) continue;
                var renderers = prefab.GetComponentsInChildren<Renderer>();
                if (renderers.Length == 0) { yield return AgesIssue.Warning($"{label} has no renderer.", k); continue; }
                if (k.fitPieces) continue; // pieces are measured and scaled to the bay
                var b = renderers[0].bounds;
                foreach (var r in renderers) b.Encapsulate(r.bounds);
                if (Mathf.Abs(b.size.x - width) > width * 0.35f || Mathf.Abs(b.size.y - height) > height * 0.35f)
                    yield return AgesIssue.Warning($"{label} measures {b.size.x:0.0} × {b.size.y:0.0} m but the kit expects {width:0.0} × {height:0.0} m. The piece is scaled sideways only, so it may look stretched.", k);
            }
        }
    }
}
