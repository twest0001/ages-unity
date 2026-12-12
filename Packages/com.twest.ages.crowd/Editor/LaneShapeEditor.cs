// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Crowd.EditorTools
{
    [CustomEditor(typeof(LaneShape))]
    public sealed class LaneShapeEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            base.BuildBody(body);
            body.Add(new Button(AddPoint) { text = "Add point", tooltip = "Extend the shape past its last point." });
        }

        void AddPoint()
        {
            var shape = (LaneShape)target;
            Undo.RecordObject(shape, "Add lane point");
            int n = shape.points.Count;
            Vector3 last = n > 0 ? shape.points[n - 1].position : Vector3.zero;
            Vector3 step = n > 1 ? (last - shape.points[n - 2].position).normalized * 5 : Vector3.forward * 5;
            shape.points.Add(new LaneShape.Point { position = last + step });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var shape = (LaneShape)target;
            if (shape.profile == null) yield return AgesIssue.Error("No lane profile: choose a Lane Profile, so the shape knows its lanes.", shape).WithAssignOrCreateAsset<LaneProfile>(shape, "profile");
            else if (shape.profile.lanes.Count == 0 || shape.profile.lanes.Count > AgesCrowdH.AGES_CROWD_MAX_LANES_PER_PROFILE)
                yield return AgesIssue.Error("The lane profile needs 1 to 16 lanes: add or remove lanes in the profile.", shape.profile);
            if (shape.points.Count < 2) yield return AgesIssue.Error("A shape needs at least two points: add points with the Scene view handles or the Points list.", shape);
            if (shape.GetComponentInParent<LaneGraphBuilder>() == null)
                yield return AgesIssue.Warning("Not under a Lane Graph Builder, so it is never cooked: move this object under a Lane Graph Builder in the Hierarchy.", shape);
        }
    }
}
