// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Crowd.EditorTools
{
    /// <summary>Walking and avoidance settings of one kind of crowd agent.</summary>
    [CustomEditor(typeof(CrowdAgentType)), CanEditMultipleObjects]
    public sealed class CrowdAgentTypeInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var movement = new AgesSection("Movement", "ages.crowd.agent.movement");
            foreach (string f in new[] { "radius", "walkSpeed", "speedVariance", "maxAcceleration", "wanderDistance" }) movement.Add(Field(f));
            body.Add(movement);
            var avoid = new AgesSection("Avoidance and lanes", "ages.crowd.agent.avoid");
            foreach (string f in new[] { "avoidance", "standingAvoidance", "queueAtClosedLanes", "laneEvents", "anyTags", "excludeTags" }) avoid.Add(Field(f));
            body.Add(avoid);
            var rep = new AgesSection("Representation by distance", "ages.crowd.agent.rep");
            rep.Add(new Label("Entries run from nearest to farthest: actor with high detail, actor with low detail, instanced mesh, nothing.") { name = "rep-hint" });
            rep[0].AddToClassList("ages-muted");
            rep.Add(Field("representation"));
            body.Add(rep);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var t = (CrowdAgentType)target;
            if (t.radius <= 0f)
                yield return AgesIssue.Info("Radius is zero: the library default radius is used.", t).At("radius")
                    .WithFix("Set 0.3 m", () => AgesUndo.Modify(t, "Set agent radius", () => t.radius = 0.3f));
            if (t.walkSpeed <= 0f)
                yield return AgesIssue.Info("Walk speed is zero: the library default speed is used.", t).At("walkSpeed")
                    .WithFix("Set 1.4 m/s", () => AgesUndo.Modify(t, "Set walk speed", () => t.walkSpeed = 1.4f));
            if (t.representation == null || t.representation.Length == 0)
                yield return AgesIssue.Warning("No representation list: agents are never shown. Add at least one entry to the Representation list.", t).At("representation");
        }
    }

    /// <summary>The widths, directions and tags of the parallel lanes along a lane shape.</summary>
    [CustomEditor(typeof(LaneProfile)), CanEditMultipleObjects]
    public sealed class LaneProfileInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("lanes"));
            var total = new Label { name = "total" };
            total.AddToClassList("ages-muted");
            body.Add(total);
            void Refresh()
            {
                var p = (LaneProfile)target;
                float w = 0f;
                foreach (var l in p.lanes) w += l.width;
                total.text = $"{p.lanes.Count} lanes, {w:0.##} m wide";
            }
            Refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (LaneProfile)target;
            if (p.lanes == null || p.lanes.Count == 0) yield return AgesIssue.Error("A profile needs at least one lane: add a lane to the Lanes list.", p).At("lanes");
            else
                for (int i = 0; i < p.lanes.Count; i++)
                {
                    if (p.lanes[i].width < 0.01f) yield return AgesIssue.Error($"Lane {i} is narrower than 1 cm: set its width to at least 0.01 m.", p).At("lanes");
                    if (p.lanes[i].direction == LaneDirection.None) yield return AgesIssue.Info($"Lane {i} has no direction: it is closed to walkers.", p).At("lanes");
                }
        }
    }

    /// <summary>A lane graph cooked from lane shapes; the data is binary, so the inspector shows its state.</summary>
    [CustomEditor(typeof(LaneGraphAsset))]
    public sealed class LaneGraphAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var asset = (LaneGraphAsset)target;
            var stats = new StatsPanel();
            stats.Set("State", asset.IsCooked ? "Cooked" : "Empty");
            stats.Set("Size", asset.IsCooked ? $"{asset.Blob.Length / 1024f:0.#} KiB" : "0");
            stats.Set("Id", asset.Id.ToString("x"));
            body.Add(stats);
            body.Add(new Label("Bake a graph from a Lane Graph Builder in the scene; it writes into this asset.") { name = "bake-hint" });
            body[body.childCount - 1].AddToClassList("ages-muted");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var a = (LaneGraphAsset)target;
            if (!a.IsCooked) yield return AgesIssue.Warning("No data: select a Lane Graph Builder in the scene and press Bake to fill this asset.", a);
        }
    }

    /// <summary>Shows crowd agents as actors, low-detail actors or instanced meshes.</summary>
    [CustomEditor(typeof(CrowdPresenter)), CanEditMultipleObjects]
    public sealed class CrowdPresenterInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var link = new AgesSection("World", "ages.crowd.presenter.world");
            link.Add(Field("world"));
            body.Add(link);
            var actors = new AgesSection("Actors", "ages.crowd.presenter.actors");
            actors.Add(Field("highPrefab"));
            actors.Add(Field("lowPrefab"));
            body.Add(actors);
            var inst = new AgesSection("Instanced mesh", "ages.crowd.presenter.instance");
            foreach (string f in new[] { "instanceMesh", "instanceMaterial", "instanceOffset", "instanceScale" }) inst.Add(Field(f));
            body.Add(inst);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (CrowdPresenter)target;
            if (!p.world)
            {
                var world = Object.FindAnyObjectByType<CrowdWorld>();
                var issue = AgesIssue.Error("No crowd world assigned: nothing is presented.", p).At("world");
                issue = issue.WithAssignOrCreateInScene<CrowdWorld>(p, "world");
                yield return issue;
            }
            if ((p.instanceMesh != null) != (p.instanceMaterial != null))
                yield return AgesIssue.Warning("Instancing needs both a mesh and a material: assign the missing one, or clear the other.", p).At("instanceMesh");
            if (!p.highPrefab && !p.lowPrefab && !p.instanceMesh)
                yield return AgesIssue.Warning("No prefab and no instance mesh: agents have nothing to show. Assign a High Prefab, a Low Prefab, or an Instance Mesh with a material.", p);
        }
    }
}
