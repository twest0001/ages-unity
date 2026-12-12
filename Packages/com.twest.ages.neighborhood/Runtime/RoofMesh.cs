// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>One sloped roof plane, for tarp anchors and tests: its outward normal and the corners an anchor can use.</summary>
    public struct RoofPlane
    {
        public Vector3 normal;
        public Vector3[] corners;
    }

    /// <summary>Builds flat-shaded roof meshes (house-local, base at y 0) and describes their planes.</summary>
    public static class RoofMesh
    {
        sealed class Faces
        {
            readonly List<Vector3> _v = new List<Vector3>();
            readonly List<Vector3> _n = new List<Vector3>();
            readonly List<int> _t = new List<int>();

            // A convex face given in any order of winding; the hint says which side is outside.
            public void Face(Vector3 outward, params Vector3[] p)
            {
                var n = Vector3.Cross(p[1] - p[0], p[2] - p[0]);
                bool flip = Vector3.Dot(n, outward) < 0f;
                n = (flip ? -n : n).normalized;
                int start = _v.Count;
                for (int i = 0; i < p.Length; i++) { _v.Add(p[i]); _n.Add(n); }
                for (int i = 1; i < p.Length - 1; i++)
                {
                    if (flip) { _t.Add(start); _t.Add(start + i + 1); _t.Add(start + i); }
                    else { _t.Add(start); _t.Add(start + i); _t.Add(start + i + 1); }
                }
            }

            public Mesh ToMesh(string name)
            {
                var m = new Mesh { name = name };
                m.SetVertices(_v); m.SetNormals(_n); m.SetTriangles(_t, 0);
                m.RecalculateBounds();
                return m;
            }
        }

        /// <summary>Half extents of the roof including the overhang.</summary>
        static Vector2 Half(float width, float depth, float overhang) => new Vector2(width * 0.5f + overhang, depth * 0.5f + overhang);

        /// <summary>The mesh of a roof shape. Gable ridges run along X. Flat roofs are built as boxes by the caller (returns null).</summary>
        public static Mesh Build(RoofShape shape, float width, float depth, float pitchDegrees, float overhang)
        {
            var h = Half(width, depth, overhang);
            var f = new Faces();
            if (shape == RoofShape.Gable)
            {
                float a = Mathf.Tan(pitchDegrees * Mathf.Deg2Rad), r = a * h.y;
                var fl = new Vector3(-h.x, 0, h.y); var fr = new Vector3(h.x, 0, h.y);
                var bl = new Vector3(-h.x, 0, -h.y); var br = new Vector3(h.x, 0, -h.y);
                var rl = new Vector3(-h.x, r, 0); var rr = new Vector3(h.x, r, 0);
                f.Face(new Vector3(0, 1, a), fl, fr, rr, rl);
                f.Face(new Vector3(0, 1, -a), br, bl, rl, rr);
                f.Face(Vector3.left, bl, fl, rl);
                f.Face(Vector3.right, fr, br, rr);
                f.Face(Vector3.down, fl, fr, br, bl);
                return f.ToMesh("Gable roof");
            }
            if (shape == RoofShape.Shed)
            {
                float a = Mathf.Tan(pitchDegrees * 0.5f * Mathf.Deg2Rad), top = 2f * a * h.y;
                var fl = new Vector3(-h.x, 0, h.y); var fr = new Vector3(h.x, 0, h.y);
                var bl = new Vector3(-h.x, 0, -h.y); var br = new Vector3(h.x, 0, -h.y);
                var tl = new Vector3(-h.x, top, -h.y); var tr = new Vector3(h.x, top, -h.y);
                f.Face(new Vector3(0, 1, a), fl, fr, tr, tl);
                f.Face(Vector3.back, bl, br, tr, tl);
                f.Face(Vector3.left, bl, fl, tl);
                f.Face(Vector3.right, fr, br, tr);
                f.Face(Vector3.down, fl, fr, br, bl);
                return f.ToMesh("Shed roof");
            }
            return null;
        }

        /// <summary>Roof height in meters above its base at the ridge (gable), the high edge (shed) or the slab (flat).</summary>
        public static float Rise(RoofShape shape, float depth, float pitchDegrees, float overhang)
        {
            float hz = depth * 0.5f + overhang;
            switch (shape)
            {
                case RoofShape.Gable: return Mathf.Tan(pitchDegrees * Mathf.Deg2Rad) * hz;
                case RoofShape.Shed: return 2f * Mathf.Tan(pitchDegrees * 0.5f * Mathf.Deg2Rad) * hz;
                default: return 0.25f;
            }
        }

        /// <summary>The planes tarps can cover, with four corner points each (pulled in from the edge), in house-local space with the roof base at y 0.</summary>
        public static List<RoofPlane> Planes(RoofShape shape, float width, float depth, float pitchDegrees, float overhang)
        {
            var h = Half(width, depth, overhang);
            float inX = width * 0.5f - 0.3f, edge = 0.4f;
            var list = new List<RoofPlane>();
            Vector3[] Quad(float zNear, float zFar, System.Func<float, float> y) => new[]
            {
                new Vector3(-inX, y(zNear), zNear), new Vector3(inX, y(zNear), zNear), new Vector3(inX, y(zFar), zFar), new Vector3(-inX, y(zFar), zFar)
            };
            if (shape == RoofShape.Gable)
            {
                float a = Mathf.Tan(pitchDegrees * Mathf.Deg2Rad);
                list.Add(new RoofPlane { normal = new Vector3(0, 1, a).normalized, corners = Quad(h.y - edge, edge, z => a * (h.y - z)) });
                list.Add(new RoofPlane { normal = new Vector3(0, 1, -a).normalized, corners = Quad(-(h.y - edge), -edge, z => a * (h.y + z)) });
            }
            else if (shape == RoofShape.Shed)
            {
                float a = Mathf.Tan(pitchDegrees * 0.5f * Mathf.Deg2Rad);
                list.Add(new RoofPlane { normal = new Vector3(0, 1, a).normalized, corners = Quad(h.y - edge, -(h.y - edge), z => a * (h.y - z)) });
            }
            else
            {
                float y = 0.25f;
                list.Add(new RoofPlane { normal = Vector3.up, corners = Quad(h.y - edge, -(h.y - edge), _ => y) });
            }
            return list;
        }
    }
}
