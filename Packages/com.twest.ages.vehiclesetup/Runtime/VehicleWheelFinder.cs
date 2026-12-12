// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>A wheel found in a vehicle model.</summary>
    public sealed class WheelCandidate
    {
        /// <summary>The nodes that make up the wheel (tyre, rim, brake disc ...).</summary>
        public readonly List<Transform> nodes = new List<Transform>();
        /// <summary>Centre of the wheel in the vehicle's local space.</summary>
        public Vector3 centre;
        /// <summary>Tyre radius in meters.</summary>
        public float radius;
        /// <summary>Tyre width in meters.</summary>
        public float width;
        /// <summary>True on the left side of the vehicle (negative X, facing forward).</summary>
        public bool left;
        /// <summary>0 for the front axle, then 1, 2, ... toward the rear.</summary>
        public int axle;
        /// <summary>True on the front axle.</summary>
        public bool front;
        /// <summary>How the wheel was recognised: "name" or "shape".</summary>
        public string how;
        /// <summary>
        /// Set on the second wheel of a model that draws both wheels of an axle as one mesh: the first wheel's pivot
        /// turns the whole mesh (both wheels turn about the same axle line), so this one gets a collider and no model.
        /// </summary>
        public WheelCandidate sharesModelWith;
        /// <summary>The first node's pivot is not at the wheel centre, so the wheel would orbit instead of spin.</summary>
        public bool pivotOffCentre;
        public string Label => (front ? "F" : "R") + (axle > 1 ? axle.ToString() : "") + (left ? "L" : "R");
    }

    /// <summary>
    /// Finds the wheels of a car or truck model: by name (wheel, tire, tyre, rueda ...), or by shape (a round, narrow
    /// part low on the body on both sides), then sorts them into left and right and into axles.
    /// The vehicle faces +Z with +Y up in its own space; pass a different forward to turn the sort around.
    /// </summary>
    public static class VehicleWheelFinder
    {
        static readonly string[] s_Names = { "wheel", "tire", "tyre", "rueda", "roue", "reifen", "rim" };
        static readonly string[] s_NotWheels = { "steering", "spare", "cap", "nut", "bolt", "hub_", "arch", "well", "fender", "guard", "mudflap", "mud", "cover", "trim", "light", "lamp" };

        /// <summary>The bounds of a renderer in the vehicle's local space.</summary>
        public static Bounds LocalBounds(Renderer r, Transform root)
        {
            Bounds b = r is SkinnedMeshRenderer smr ? smr.localBounds : (r is MeshRenderer mr && mr.GetComponent<MeshFilter>() != null && mr.GetComponent<MeshFilter>().sharedMesh != null
                ? mr.GetComponent<MeshFilter>().sharedMesh.bounds : new Bounds(Vector3.zero, Vector3.zero));
            if (b.size == Vector3.zero && !(r is SkinnedMeshRenderer))
            {
                var w = r.bounds;
                var wb = new Bounds(root.InverseTransformPoint(w.center), Vector3.zero);
                foreach (var c in Corners(w)) wb.Encapsulate(root.InverseTransformPoint(c));
                return wb;
            }
            var result = new Bounds(root.InverseTransformPoint(r.transform.TransformPoint(b.center)), Vector3.zero);
            var m = r.transform.localToWorldMatrix;
            foreach (var c in Corners(b)) result.Encapsulate(root.InverseTransformPoint(m.MultiplyPoint3x4(c)));
            return result;
        }

        static IEnumerable<Vector3> Corners(Bounds b)
        {
            for (int i = 0; i < 8; i++)
                yield return b.center + Vector3.Scale(b.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1));
        }

        static Bounds Union(IEnumerable<Renderer> renderers, Transform root, out bool any)
        {
            any = false;
            var total = new Bounds();
            foreach (var r in renderers)
            {
                var b = LocalBounds(r, root);
                if (!any) { total = b; any = true; } else total.Encapsulate(b);
            }
            return total;
        }

        /// <summary>The bounds of everything that is not a wheel, in vehicle space.</summary>
        public static Bounds BodyBounds(GameObject root, IEnumerable<WheelCandidate> wheels, out bool any)
        {
            var skip = new HashSet<Transform>();
            if (wheels != null) foreach (var w in wheels) foreach (var n in w.nodes) skip.Add(n);
            var list = new List<Renderer>();
            foreach (var r in root.GetComponentsInChildren<Renderer>(false))
            {
                if (r is ParticleSystemRenderer || r is TrailRenderer || r is LineRenderer) continue;
                bool wheel = false;
                for (var t = r.transform; t != null && t != root.transform; t = t.parent) if (skip.Contains(t)) { wheel = true; break; }
                if (!wheel) list.Add(r);
            }
            return Union(list, root.transform, out any);
        }

        static bool NameIsWheel(string name)
        {
            string n = name.ToLowerInvariant();
            foreach (var bad in s_NotWheels) if (n.Contains(bad)) return false;
            foreach (var good in s_Names) if (n.Contains(good)) return true;
            return false;
        }

        /// <summary>Finds the wheels under <paramref name="root"/>, sorted front to back, left before right.</summary>
        public static List<WheelCandidate> Find(GameObject root, bool forwardIsMinusZ = false)
        {
            var found = ByName(root);
            var vehicleBounds = Union(root.GetComponentsInChildren<Renderer>(false), root.transform, out bool any);
            if (!any) return new List<WheelCandidate>();
            if (found.Count < 2) found = ByShape(root, vehicleBounds);
            found = Merge(found);
            Sort(found, forwardIsMinusZ);
            return found;
        }

        static List<WheelCandidate> ByName(GameObject root)
        {
            var list = new List<WheelCandidate>();
            void Visit(Transform t)
            {
                if (t != root.transform && NameIsWheel(t.name))
                {
                    var renderers = t.GetComponentsInChildren<Renderer>(false);
                    var b = Union(renderers, root.transform, out bool any);
                    if (any && b.size.sqrMagnitude > 1e-6f)
                    {
                        var pair = SplitAxle(t, b, root.transform);
                        if (pair != null) { list.AddRange(pair); return; }
                        var c = Describe(t, b, root.transform, "name");
                        if (c != null) { list.Add(c); return; } // the wheel's own children belong to it
                    }
                }
                for (int i = 0; i < t.childCount; i++) Visit(t.GetChild(i));
            }
            Visit(root.transform);
            return list;
        }

        /// <summary>
        /// A mesh that draws both wheels of an axle (a single "rear wheels" part): wide, with a round side view. It is
        /// split at the biggest gap in its vertices into a left and a right wheel.
        /// </summary>
        static List<WheelCandidate> SplitAxle(Transform node, Bounds b, Transform root)
        {
            Vector3 s = b.size;
            float d = Mathf.Max(s.y, s.z);
            if (s.x < d * 1.5f || Mathf.Abs(s.y - s.z) > d * 0.25f) return null;
            var pts = new List<Vector3>();
            foreach (var r in node.GetComponentsInChildren<Renderer>(false))
            {
                Mesh m = r is SkinnedMeshRenderer smr ? smr.sharedMesh : (r.TryGetComponent(out MeshFilter mf) ? mf.sharedMesh : null);
                if (m == null || !m.isReadable) continue;
                var mat = root.worldToLocalMatrix * r.transform.localToWorldMatrix;
                foreach (var v in m.vertices) pts.Add(mat.MultiplyPoint3x4(v));
            }
            float gapLo = b.center.x, gapHi = b.center.x;
            if (pts.Count > 8)
            {
                pts.Sort((p, q) => p.x.CompareTo(q.x));
                float best = 0f;
                for (int i = 0; i + 1 < pts.Count; i++)
                {
                    float gap = pts[i + 1].x - pts[i].x;
                    if (gap > best) { best = gap; gapLo = pts[i].x; gapHi = pts[i + 1].x; }
                }
                if (best < s.x * 0.1f) return null; // one solid piece, not two wheels
            }
            Bounds Side(bool leftSide)
            {
                bool any = false; var sb = new Bounds();
                foreach (var p in pts)
                {
                    if (leftSide ? p.x > gapLo : p.x < gapHi) continue;
                    if (!any) { sb = new Bounds(p, Vector3.zero); any = true; } else sb.Encapsulate(p);
                }
                if (any) return sb;
                float w = d * 0.45f; // unreadable mesh: assume tyres of a typical width at both ends
                return new Bounds(new Vector3(leftSide ? b.min.x + w * 0.5f : b.max.x - w * 0.5f, b.center.y, b.center.z), new Vector3(w, s.y, s.z));
            }
            WheelCandidate Make(Bounds sb) => new WheelCandidate
            {
                centre = sb.center, radius = (sb.size.y + sb.size.z) * 0.25f, width = sb.size.x, how = "name",
            };
            var left = Make(Side(true)); var right = Make(Side(false));
            if (left.radius < 0.05f || right.radius < 0.05f) return null;
            left.nodes.Add(node); right.nodes.Add(node);
            right.sharesModelWith = left;
            return new List<WheelCandidate> { left, right };
        }

        static WheelCandidate Describe(Transform node, Bounds b, Transform root, string how)
        {
            // The axle runs along the narrowest side; the tyre radius is half the mean of the other two.
            Vector3 s = b.size;
            int narrow = s.x <= s.y && s.x <= s.z ? 0 : (s.y <= s.z ? 1 : 2);
            float width = s[narrow];
            float diameter = 0f;
            int n = 0;
            for (int i = 0; i < 3; i++) if (i != narrow) { diameter += s[i]; n++; }
            diameter /= n;
            if (diameter < 0.05f) return null;
            // A wheel stands on its side: the axle is along X (a fender or a door is not).
            if (how == "name" && narrow != 0 && width > diameter * 0.9f) return null;
            var c = new WheelCandidate { centre = b.center, radius = diameter * 0.5f, width = narrow == 0 ? width : Mathf.Min(width, diameter * 0.5f), how = how };
            c.nodes.Add(node);
            return c;
        }

        static List<WheelCandidate> ByShape(GameObject root, Bounds vehicle)
        {
            var list = new List<WheelCandidate>();
            foreach (var r in root.GetComponentsInChildren<Renderer>(false))
            {
                if (r is ParticleSystemRenderer || r is TrailRenderer || r is LineRenderer) continue;
                var b = LocalBounds(r, root.transform);
                Vector3 s = b.size;
                if (s.x <= 0 || s.y <= 0 || s.z <= 0) continue;
                // round in the side view, narrower than it is tall, axle across the vehicle
                float round = Mathf.Abs(s.y - s.z) / Mathf.Max(s.y, s.z);
                if (round > 0.15f || s.x > Mathf.Min(s.y, s.z) * 0.9f) continue;
                float diameter = (s.y + s.z) * 0.5f;
                if (diameter < 0.2f || diameter > vehicle.size.y * 0.7f) continue;
                if (b.min.y > vehicle.min.y + diameter * 0.8f) continue; // low on the body
                if (Mathf.Abs(b.center.x) < vehicle.extents.x * 0.35f) continue; // out at the sides
                var c = Describe(r.transform, b, root.transform, "shape");
                if (c != null) list.Add(c);
            }
            return list;
        }

        /// <summary>Joins tyre, rim and dual tyres at the same corner into one wheel.</summary>
        static List<WheelCandidate> Merge(List<WheelCandidate> input)
        {
            var result = new List<WheelCandidate>();
            foreach (var c in input)
            {
                WheelCandidate into = null;
                foreach (var r in result)
                {
                    bool sameSide = Mathf.Sign(r.centre.x) == Mathf.Sign(c.centre.x);
                    float dz = Mathf.Abs(r.centre.z - c.centre.z), dy = Mathf.Abs(r.centre.y - c.centre.y);
                    float dx = Mathf.Abs(r.centre.x - c.centre.x);
                    if (sameSide && dz < Mathf.Max(r.radius, c.radius) * 0.5f && dy < Mathf.Max(r.radius, c.radius) * 0.5f && dx < Mathf.Max(r.radius, c.radius) * 1.3f)
                    { into = r; break; }
                }
                if (into == null) { result.Add(c); continue; }
                // keep the larger radius, widen to cover both, and average the centre in X for dual tyres
                float minX = Mathf.Min(into.centre.x - into.width * 0.5f, c.centre.x - c.width * 0.5f);
                float maxX = Mathf.Max(into.centre.x + into.width * 0.5f, c.centre.x + c.width * 0.5f);
                if (c.radius > into.radius) { into.radius = c.radius; into.centre.y = c.centre.y; into.centre.z = c.centre.z; }
                into.centre.x = (minX + maxX) * 0.5f;
                into.width = maxX - minX;
                into.nodes.AddRange(c.nodes);
            }
            return result;
        }

        static void Sort(List<WheelCandidate> wheels, bool reverse)
        {
            float sign = reverse ? -1f : 1f;
            foreach (var w in wheels) w.left = (w.centre.x * sign) < 0f;
            wheels.Sort((a, b) => (b.centre.z * sign).CompareTo(a.centre.z * sign));
            // Wheels within half a radius along Z are on one axle.
            int axle = -1;
            float groupZ = 0f;
            foreach (var w in wheels)
            {
                if (axle < 0 || Mathf.Abs(w.centre.z - groupZ) > w.radius * 0.5f) { axle++; groupZ = w.centre.z; }
                w.axle = axle;
                w.front = axle == 0;
            }
            wheels.Sort((a, b) => a.axle != b.axle ? a.axle.CompareTo(b.axle) : (a.left == b.left ? 0 : (a.left ? -1 : 1)));
        }

        /// <summary>Sets <see cref="WheelCandidate.pivotOffCentre"/> for each wheel against the vehicle root.</summary>
        public static void CheckPivots(GameObject root, List<WheelCandidate> wheels)
        {
            foreach (var w in wheels)
            {
                Vector3 pivot = root.transform.InverseTransformPoint(w.nodes[0].position);
                w.pivotOffCentre = w.nodes.Count > 1 || (pivot - w.centre).magnitude > w.radius * 0.1f;
            }
        }
    }
}
