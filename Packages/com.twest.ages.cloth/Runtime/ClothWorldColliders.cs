// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>
    /// World colliders from PhysX: sphere, capsule, box and convex mesh colliders near a cloth,
    /// nearest first. Allocates only when a convex mesh is seen for the first time.
    /// </summary>
    sealed unsafe class ClothWorldColliders : IDisposable
    {
        const int QueryCapacity = 512;
        readonly Collider[] _hits = new Collider[QueryCapacity];
        readonly float[] _distance = new float[QueryCapacity];
        readonly int[] _order = new int[QueryCapacity];

        struct Convex
        {
            public NativeArray<AgesClothVec4> Planes;
            public NativeArray<AgesVec3> Points;
        }

        readonly Dictionary<(EntityId, Vector3), Convex> _convex = new Dictionary<(EntityId, Vector3), Convex>();

        /// <summary>Fills dest[offset..] and returns the count (at most AGES_CLOTH_MAX_WORLD_COLLIDERS).</summary>
        public int Gather(PhysicsScene physics, Bounds bounds, int mask, Transform ignore, NativeArray<AgesClothCollider> dest, int offset)
        {
            int found = physics.OverlapBox(bounds.center, bounds.extents, _hits, Quaternion.identity, mask, QueryTriggerInteraction.Ignore);
            int n = 0;
            for (int i = 0; i < found; i++)
            {
                var c = _hits[i];
                if (ignore && c.transform.IsChildOf(ignore)) continue;
                float d = (c.bounds.center - bounds.center).sqrMagnitude;
                // Insertion sort keeps the nearest first; ties keep query order.
                int at = n++;
                while (at > 0 && _distance[at - 1] > d)
                {
                    _distance[at] = _distance[at - 1];
                    _order[at] = _order[at - 1];
                    at--;
                }
                _distance[at] = d;
                _order[at] = i;
            }
            int count = 0;
            for (int i = 0; i < n && count < AgesClothH.AGES_CLOTH_MAX_WORLD_COLLIDERS; i++)
            {
                var collider = new AgesClothCollider { bone = AgesClothH.AGES_CLOTH_INDEX_NONE };
                if (!Convert(_hits[_order[i]], ref collider)) continue;
                dest[offset + count++] = collider;
            }
            Array.Clear(_hits, 0, found);
            return count;
        }

        bool Convert(Collider source, ref AgesClothCollider c)
        {
            var t = source.transform;
            var scale = t.lossyScale;
            var abs = new Vector3(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z));
            c.rotation = new AgesQuat { w = 1 };
            switch (source)
            {
                case SphereCollider s:
                    c.type = AgesClothH.AGES_CLOTH_COLLIDER_SPHERE;
                    c.p0 = ClothCook.Vec(t.TransformPoint(s.center));
                    c.radius0 = s.radius * Mathf.Max(abs.x, Mathf.Max(abs.y, abs.z));
                    return c.radius0 > 0;
                case CapsuleCollider k:
                {
                    var axis = k.direction == 0 ? Vector3.right : k.direction == 1 ? Vector3.up : Vector3.forward;
                    float along = k.direction == 0 ? abs.x : k.direction == 1 ? abs.y : abs.z;
                    float around = k.direction == 0 ? Mathf.Max(abs.y, abs.z) : k.direction == 1 ? Mathf.Max(abs.x, abs.z) : Mathf.Max(abs.x, abs.y);
                    float radius = k.radius * around;
                    float half = Mathf.Max(0, k.height * along * 0.5f - radius);
                    var centre = t.TransformPoint(k.center);
                    var direction = t.rotation * axis;
                    c.type = half > 0 ? AgesClothH.AGES_CLOTH_COLLIDER_CAPSULE : AgesClothH.AGES_CLOTH_COLLIDER_SPHERE;
                    c.p0 = ClothCook.Vec(centre - direction * half);
                    c.p1 = ClothCook.Vec(centre + direction * half);
                    c.radius0 = c.radius1 = radius;
                    return radius > 0;
                }
                case BoxCollider b:
                {
                    var q = t.rotation;
                    var half = Vector3.Scale(b.size * 0.5f, abs);
                    c.type = AgesClothH.AGES_CLOTH_COLLIDER_BOX;
                    c.p0 = ClothCook.Vec(t.TransformPoint(b.center));
                    c.rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
                    c.half_extents = ClothCook.Vec(half);
                    return half.x > 0 && half.y > 0 && half.z > 0;
                }
                case MeshCollider m when m.convex && m.sharedMesh:
                {
                    var key = (m.sharedMesh.GetEntityId(), scale);
                    if (!_convex.TryGetValue(key, out var cached))
                    {
                        cached = Cache(m.sharedMesh, scale);
                        _convex[key] = cached;
                    }
                    if (!cached.Planes.IsCreated) return false;
                    var q = t.rotation;
                    c.type = AgesClothH.AGES_CLOTH_COLLIDER_CONVEX;
                    c.p0 = ClothCook.Vec(t.position);
                    c.rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
                    c.planes = (AgesClothVec4*)cached.Planes.GetUnsafeReadOnlyPtr();
                    c.plane_count = (uint)cached.Planes.Length;
                    if (cached.Points.IsCreated)
                    {
                        c.points = (AgesVec3*)cached.Points.GetUnsafeReadOnlyPtr();
                        c.point_count = (uint)cached.Points.Length;
                    }
                    return true;
                }
                default:
                    return false;
            }
        }

        static Convex Cache(Mesh mesh, Vector3 scale)
        {
            var result = new Convex();
            if (!ClothHull.TryBuild(mesh, scale, out var hull)) return result;
            result.Planes = new NativeArray<AgesClothVec4>(hull.planes.Length, Allocator.Persistent);
            for (int i = 0; i < hull.planes.Length; i++)
            {
                var p = hull.planes[i];
                result.Planes[i] = new AgesClothVec4 { x = p.x, y = p.y, z = p.z, w = p.w };
            }
            if (hull.points.Length > 0)
            {
                result.Points = new NativeArray<AgesVec3>(hull.points.Length, Allocator.Persistent);
                for (int i = 0; i < hull.points.Length; i++) result.Points[i] = ClothCook.Vec(hull.points[i]);
            }
            return result;
        }

        public void Dispose()
        {
            foreach (var c in _convex.Values)
            {
                if (c.Planes.IsCreated) c.Planes.Dispose();
                if (c.Points.IsCreated) c.Points.Dispose();
            }
            _convex.Clear();
        }
    }
}
