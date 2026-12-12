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
    /// <summary>The crowd simulation: lane graph, seed and level-of-detail distances. Created once per scene.</summary>
    [CustomEditor(typeof(CrowdWorld)), CanEditMultipleObjects]
    public sealed class CrowdWorldInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (CrowdWorld)target;
            if (!w.graph) yield return AgesIssue.Error("No lane graph assigned: agents have nowhere to walk.", w).At("graph")
                .WithFix("Create lane graph", () => AgesFixes.Assign(w, "graph", AgesFixes.CreateAsset<LaneGraphAsset>("Crowd")));
            else if (!w.graph.IsCooked) yield return AgesIssue.Warning("The lane graph is empty: select a Lane Graph Builder in the scene and press Bake to fill it.", w).At("graph");
        }
    }

    /// <summary>Spawns agents of one type into a crowd world.</summary>
    [CustomEditor(typeof(CrowdSpawner)), CanEditMultipleObjects]
    public sealed class CrowdSpawnerInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (CrowdSpawner)target;
            if (!s.agentType) yield return AgesIssue.Error("No agent type assigned.", s).At("agentType")
                .WithFix("Create agent type", () => AgesFixes.Assign(s, "agentType", AgesFixes.CreateAsset<CrowdAgentType>("Crowd")));
            if (!s.world)
            {
                var world = Object.FindAnyObjectByType<CrowdWorld>();
                var issue = AgesIssue.Error("No crowd world assigned.", s).At("world");
                issue = issue.WithAssignOrCreateInScene<CrowdWorld>(s, "world");
                yield return issue;
            }
        }
    }

    /// <summary>A point of view the crowd's level of detail is measured from (usually the camera).</summary>
    [CustomEditor(typeof(CrowdViewer)), CanEditMultipleObjects]
    public sealed class CrowdViewerInspector : AgesInspector { }

    /// <summary>A moving obstacle agents steer around.</summary>
    [CustomEditor(typeof(CrowdObstacle)), CanEditMultipleObjects]
    public sealed class CrowdObstacleInspector : AgesInspector
    {
        void OnSceneGUI()
        {
            var t = (CrowdObstacle)target;
            Handles.color = new Color(1f, 0.6f, 0.2f, 0.9f);
            EditorGUI.BeginChangeCheck();
            float value = Handles.RadiusHandle(Quaternion.identity, t.transform.position, t.radius);
            if (EditorGUI.EndChangeCheck())
                AgesUndo.Modify(t, "Change Crowd Obstacle Radius", () => t.radius = Mathf.Max(0f, value));
        }
    }

    /// <summary>Opens and closes a lane; agents queue at a closed gate.</summary>
    [CustomEditor(typeof(LaneGate)), CanEditMultipleObjects]
    public sealed class LaneGateInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var g = (LaneGate)target;
            if (!g.world) yield return AgesIssue.Error("No crowd world assigned.", g).WithAssignOrCreateInScene<CrowdWorld>(g, "world");
            if (!g.builder && !g.shape) yield return AgesIssue.Warning("Neither a lane graph builder nor a lane shape is assigned: the gate has no lane. Assign one of them in the Builder or Shape field.", g).At("shape");
        }
    }
}
