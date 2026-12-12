// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>One street: a curve through local-space points, with a lane profile.</summary>
    [AddComponentMenu("AGES/Crowd/Lane Shape")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed class LaneShape : MonoBehaviour
    {
        [Serializable]
        public struct Point
        {
            [Tooltip("Position of the point in the shape's local space, in meters.")]
            public Vector3 position;
            [Tooltip("Smooth points use the two handles.")] public bool smooth;
            [Tooltip("Curve handle before the point, relative to it; used when the point is smooth.")]
            public Vector3 inHandle;
            [Tooltip("Curve handle after the point, relative to it; used when the point is smooth.")]
            public Vector3 outHandle;
        }

        [Tooltip("Lane profile that describes the lanes across the street.")]
        public LaneProfile profile;
        [Tooltip("Join the last point back to the first to form a loop.")]
        public bool closed;
        [Tooltip("Flip the profile so its lanes run the other way.")]
        public bool reverseProfile;
        [Tooltip("Tag bits added to every lane of this shape.")] public uint tags;
        public List<Point> points = new List<Point>
        {
            new Point { position = new Vector3(0, 0, 0) },
            new Point { position = new Vector3(0, 0, 10) },
        };

        public Vector3 WorldPosition(int i) => transform.TransformPoint(points[i].position);

        void OnDrawGizmos()
        {
            Gizmos.color = new Color(0.3f, 0.8f, 1f, 0.8f);
            int segments = closed ? points.Count : points.Count - 1;
            for (int i = 0; i < segments; i++)
            {
                var a = points[i];
                var b = points[(i + 1) % points.Count];
                Vector3 p0 = transform.TransformPoint(a.position), p3 = transform.TransformPoint(b.position);
                Vector3 p1 = a.smooth ? transform.TransformPoint(a.position + a.outHandle) : p0;
                Vector3 p2 = b.smooth ? transform.TransformPoint(b.position + b.inHandle) : p3;
                Vector3 prev = p0;
                for (int s = 1; s <= 16; s++)
                {
                    float t = s / 16f, u = 1 - t;
                    Vector3 p = u * u * u * p0 + 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t * p3;
                    Gizmos.DrawLine(prev, p);
                    prev = p;
                }
            }
        }
    }
}
