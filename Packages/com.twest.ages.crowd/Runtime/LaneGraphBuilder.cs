// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>Cooks the Lane Shapes under this object into a Lane Graph asset.</summary>
    [AddComponentMenu("AGES/Crowd/Lane Graph Builder")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed class LaneGraphBuilder : MonoBehaviour
    {
        [Tooltip("Lane graph asset that the build writes its result to.")]
        public LaneGraphAsset output;
        [Tooltip("0 uses the library's default.")] [Min(0)] public float tessellationTolerance;
        [Min(0)] public float snapDistance;
        [Range(0, 180)] public float snapAngle;

        /// <summary>Hierarchy order; a shape's index is its zone index in the graph.</summary>
        public LaneShape[] Shapes() => GetComponentsInChildren<LaneShape>();

        public int ZoneOf(LaneShape shape) => Array.IndexOf(Shapes(), shape);

        public byte[] Cook()
        {
            var shapes = Shapes();
            if (shapes.Length == 0) throw new InvalidOperationException("add at least one Lane Shape as a child");

            var lanes = new List<AgesCrowdLaneDesc>();
            var profiles = new List<AgesCrowdLaneProfile>();
            var profileIndex = new Dictionary<LaneProfile, uint>();
            var cooked = new List<AgesCrowdShape>();
            var points = new List<AgesCrowdShapePoint>();

            foreach (var shape in shapes)
            {
                if (shape.profile == null) throw new InvalidOperationException($"'{shape.name}' has no lane profile");
                if (shape.points.Count < 2) throw new InvalidOperationException($"'{shape.name}' needs two points");
                if (!profileIndex.TryGetValue(shape.profile, out uint p))
                {
                    p = (uint)profiles.Count;
                    profileIndex[shape.profile] = p;
                    profiles.Add(new AgesCrowdLaneProfile { first_lane = (uint)lanes.Count, lane_count = (uint)shape.profile.lanes.Count });
                    foreach (var l in shape.profile.lanes)
                        lanes.Add(new AgesCrowdLaneDesc { width = l.width, direction = (uint)l.direction, tags = l.tags });
                }
                cooked.Add(new AgesCrowdShape
                {
                    type = AgesCrowdH.AGES_CROWD_SHAPE_SPLINE,
                    profile = p,
                    first_point = (uint)points.Count,
                    point_count = (uint)shape.points.Count,
                    tags = shape.tags,
                    flags = (shape.closed ? AgesCrowdH.AGES_CROWD_SHAPE_CLOSED : 0u)
                          | (shape.reverseProfile ? AgesCrowdH.AGES_CROWD_SHAPE_REVERSE_PROFILE : 0u),
                });
                var t = shape.transform;
                foreach (var point in shape.points)
                    points.Add(new AgesCrowdShapePoint
                    {
                        position = CrowdSystem.Vec(t.TransformPoint(point.position)),
                        in_tangent = CrowdSystem.Vec(t.TransformVector(point.inHandle)),
                        out_tangent = CrowdSystem.Vec(t.TransformVector(point.outHandle)),
                        up = CrowdSystem.Vec(t.up),
                        type = point.smooth ? AgesCrowdH.AGES_CROWD_POINT_BEZIER : AgesCrowdH.AGES_CROWD_POINT_SHARP,
                        profile = AgesCrowdH.AGES_CROWD_NO_LANE,
                    });
            }

            var blob = CrowdSystem.Cook(lanes.ToArray(), profiles.ToArray(), cooked.ToArray(), points.ToArray(),
                                        tessellationTolerance, snapDistance, snapAngle * Mathf.Deg2Rad);
            if (output != null) output.SetBlob(blob);
            return blob;
        }
    }
}
