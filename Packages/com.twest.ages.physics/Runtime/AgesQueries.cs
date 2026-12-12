// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// Which shapes a query sees. The default sees every queryable shape (like Unity's
    /// default layer mask). With UseChannel, a shape blocks or touches according to how
    /// it answers that channel.
    /// </summary>
    [Serializable]
    public struct AgesQueryFilter
    {
        [Tooltip("Filter by the collision channel below instead of by the object channels.")]
        public bool useChannel;
        [Range(0, 63)] public int channel;
        /// <summary>Object channels to leave out (without UseChannel).</summary>
        [Tooltip("Object channels to leave out (without UseChannel).")]
        public ulong excludeChannels;
        [Tooltip("Body that the query ignores.")]
        public AgesBody ignoreBody;
        [Tooltip("Include trigger shapes in the results.")]
        public bool includeTriggers;
        /// <summary>Hit mesh triangles from behind too.</summary>
        [Tooltip("Hit mesh triangles from behind too.")]
        public bool backFaces;

        public static AgesQueryFilter Everything => default;
        public static AgesQueryFilter Channel(int channel) => new AgesQueryFilter { useChannel = true, channel = channel };
        public static AgesQueryFilter Excluding(params int[] channels)
        {
            var f = new AgesQueryFilter();
            foreach (int c in channels) f.excludeChannels |= 1UL << c;
            return f;
        }

        internal void Apply(ref AgesPhysQuery q)
        {
            if (useChannel)
            {
                q.filter_mode = AgesPhysH.AGES_PHYS_QUERY_MODE_CHANNEL;
                q.channel = (uint)channel;
            }
            else
            {
                q.filter_mode = AgesPhysH.AGES_PHYS_QUERY_MODE_OBJECTS;
                q.object_mask = ~excludeChannels;
            }
            if (ignoreBody != null) q.ignore_body = ignoreBody.Handle;
            if (includeTriggers) q.flags |= AgesPhysH.AGES_PHYS_QUERY_PROBES;
            if (backFaces) q.flags |= AgesPhysH.AGES_PHYS_QUERY_BACKFACES;
        }
    }

    public struct AgesRaycastHit
    {
        public AgesBody body;              // null on static level geometry
        public AgesCollider collider;      // null on mirrored Unity geometry
        public Component component;        // the collider hit (AGES, or the mirrored Unity one)
        public Vector3 point;
        public Vector3 normal;
        public float distance;
        public int shapeIndex;
        public bool initialOverlap;
        public Transform transform => component != null ? component.transform : null;
    }

    /// <summary>Builders for raw queries (batches and jobs).</summary>
    public static class AgesQuery
    {
        public const float MaxDistance = 100000f;

        static AgesPhysQuery Base(int kind, Vector3 origin, in AgesQueryFilter filter)
        {
            var q = new AgesPhysQuery { kind = kind, origin = origin.ToAges(), rotation = Quaternion.identity.ToAges(), max_hits = 1 };
            filter.Apply(ref q);
            return q;
        }

        public static AgesPhysQuery Ray(Vector3 origin, Vector3 direction, float distance = Mathf.Infinity, AgesQueryFilter filter = default)
        {
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_RAY, origin, filter);
            q.dir = direction.normalized.ToAges();
            q.length = Mathf.Min(distance, MaxDistance);
            return q;
        }

        public static AgesPhysQuery SphereCast(Vector3 origin, float radius, Vector3 direction, float distance = Mathf.Infinity,
                                               AgesQueryFilter filter = default)
        {
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_SWEEP, origin, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_SPHERE;
            q.radius = radius;
            q.dir = direction.normalized.ToAges();
            q.length = Mathf.Min(distance, MaxDistance);
            return q;
        }

        public static AgesPhysQuery BoxCast(Vector3 center, Vector3 halfExtents, Quaternion rotation, Vector3 direction,
                                            float distance = Mathf.Infinity, AgesQueryFilter filter = default)
        {
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_SWEEP, center, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_BOX;
            q.p0 = halfExtents.ToAges();
            q.rotation = rotation.normalized.ToAges();
            q.dir = direction.normalized.ToAges();
            q.length = Mathf.Min(distance, MaxDistance);
            return q;
        }

        public static AgesPhysQuery CapsuleCast(Vector3 point1, Vector3 point2, float radius, Vector3 direction,
                                                float distance = Mathf.Infinity, AgesQueryFilter filter = default)
        {
            var center = (point1 + point2) * 0.5f;
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_SWEEP, center, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_CAPSULE;
            q.p0 = (point1 - center).ToAges();
            q.p1 = (point2 - center).ToAges();
            q.radius = radius;
            q.dir = direction.normalized.ToAges();
            q.length = Mathf.Min(distance, MaxDistance);
            return q;
        }

        public static AgesPhysQuery OverlapSphere(Vector3 center, float radius, AgesQueryFilter filter = default)
        {
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_OVERLAP, center, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_SPHERE;
            q.radius = radius;
            return q;
        }

        public static AgesPhysQuery OverlapBox(Vector3 center, Vector3 halfExtents, Quaternion rotation, AgesQueryFilter filter = default)
        {
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_OVERLAP, center, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_BOX;
            q.p0 = halfExtents.ToAges();
            q.rotation = rotation.normalized.ToAges();
            return q;
        }

        public static AgesPhysQuery OverlapCapsule(Vector3 point1, Vector3 point2, float radius, AgesQueryFilter filter = default)
        {
            var center = (point1 + point2) * 0.5f;
            var q = Base(AgesPhysH.AGES_PHYS_QUERY_OVERLAP, center, filter);
            q.geom = AgesPhysH.AGES_PHYS_GEOM_CAPSULE;
            q.p0 = (point1 - center).ToAges();
            q.p1 = (point2 - center).ToAges();
            q.radius = radius;
            return q;
        }
    }

    /// <summary>
    /// Scene queries against the AGES world (Unity's Physics.* queries do not see it).
    /// Queries see the world as of the last step plus changes made since.
    /// </summary>
    public static unsafe class AgesPhysics
    {
        const int MaxHits = 256;

        static AgesPhysicsWorld Pick(AgesPhysicsWorld world)
        {
            world = world != null ? world : AgesPhysicsWorld.Default;
            if (world == null || !world.IsBuilt) return null;
            world.Flush();
            return world;
        }

        static int Run(AgesPhysicsWorld world, AgesPhysQuery query, AgesPhysHit* hits, int capacity)
        {
            query.max_hits = (uint)capacity;
            uint count = 0;
            var batch = new AgesPhysQueryBatch
            {
                world = world.Handle,
                queries = new AgesCview { data = &query, count = 1, stride = (uint)sizeof(AgesPhysQuery) },
                hits = new AgesView { data = hits, count = (ulong)capacity, stride = (uint)sizeof(AgesPhysHit) },
                counts = new AgesView { data = &count, count = 1, stride = sizeof(uint) },
                per_query_capacity = (uint)capacity,
            };
            int r = PhysSystem.Api.query_range(PhysSystem.Context, &batch, 0, 1);
            AgesCore.Check(r, "query_range");
            return (int)(count & ~AgesPhysH.AGES_PHYS_COUNT_TRUNCATED);
        }

        /// <summary>Turns a raw hit into components. False if the body no longer exists.</summary>
        public static bool Resolve(AgesPhysicsWorld world, in AgesPhysHit hit, out AgesRaycastHit result)
        {
            result = default;
            var record = world.Resolve(hit.body);
            if (record == null) return false;
            result.body = record.Body;
            result.component = record.ShapeOwner(hit.shape);
            result.collider = result.component as AgesCollider;
            result.point = hit.position.ToUnity();
            result.normal = hit.normal.ToUnity();
            result.distance = hit.distance;
            result.shapeIndex = (int)hit.shape;
            result.initialOverlap = (hit.flags & AgesPhysH.AGES_PHYS_HIT_INITIAL_OVERLAP) != 0;
            return true;
        }

        static bool Closest(AgesPhysicsWorld world, AgesPhysQuery q, out AgesRaycastHit hit)
        {
            hit = default;
            if (world == null) return false;
            AgesPhysHit h;
            return Run(world, q, &h, 1) > 0 && Resolve(world, h, out hit);
        }

        static AgesRaycastHit[] All(AgesPhysicsWorld world, AgesPhysQuery q)
        {
            if (world == null) return Array.Empty<AgesRaycastHit>();
            q.flags |= AgesPhysH.AGES_PHYS_QUERY_MULTI;
            var hits = stackalloc AgesPhysHit[MaxHits];
            int n = Run(world, q, hits, MaxHits);
            var list = new List<AgesRaycastHit>(n);
            for (int i = 0; i < n; i++)
                if (Resolve(world, hits[i], out var r)) list.Add(r);
            return list.ToArray();
        }

        public static bool Raycast(Vector3 origin, Vector3 direction, out AgesRaycastHit hit, float maxDistance = Mathf.Infinity,
                                   AgesQueryFilter filter = default, AgesPhysicsWorld world = null) =>
            Closest(Pick(world), AgesQuery.Ray(origin, direction, maxDistance, filter), out hit);

        /// <summary>Every touching hit up to and including the first blocking one, in distance order.</summary>
        public static AgesRaycastHit[] RaycastAll(Vector3 origin, Vector3 direction, float maxDistance = Mathf.Infinity,
                                                  AgesQueryFilter filter = default, AgesPhysicsWorld world = null) =>
            All(Pick(world), AgesQuery.Ray(origin, direction, maxDistance, filter));

        public static bool SphereCast(Vector3 origin, float radius, Vector3 direction, out AgesRaycastHit hit,
                                      float maxDistance = Mathf.Infinity, AgesQueryFilter filter = default, AgesPhysicsWorld world = null) =>
            Closest(Pick(world), AgesQuery.SphereCast(origin, radius, direction, maxDistance, filter), out hit);

        public static bool BoxCast(Vector3 center, Vector3 halfExtents, Vector3 direction, out AgesRaycastHit hit,
                                   Quaternion rotation, float maxDistance = Mathf.Infinity, AgesQueryFilter filter = default,
                                   AgesPhysicsWorld world = null) =>
            Closest(Pick(world), AgesQuery.BoxCast(center, halfExtents, rotation, direction, maxDistance, filter), out hit);

        public static bool CapsuleCast(Vector3 point1, Vector3 point2, float radius, Vector3 direction, out AgesRaycastHit hit,
                                       float maxDistance = Mathf.Infinity, AgesQueryFilter filter = default, AgesPhysicsWorld world = null) =>
            Closest(Pick(world), AgesQuery.CapsuleCast(point1, point2, radius, direction, maxDistance, filter), out hit);

        static Component[] Overlap(AgesPhysicsWorld world, AgesPhysQuery q)
        {
            if (world == null) return Array.Empty<Component>();
            var hits = stackalloc AgesPhysHit[MaxHits];
            int n = Run(world, q, hits, MaxHits);
            var list = new List<Component>(n);
            for (int i = 0; i < n; i++)
                if (Resolve(world, hits[i], out var r) && r.component != null) list.Add(r.component);
            return list.ToArray();
        }

        public static Component[] OverlapSphere(Vector3 center, float radius, AgesQueryFilter filter = default, AgesPhysicsWorld world = null) =>
            Overlap(Pick(world), AgesQuery.OverlapSphere(center, radius, filter));

        public static Component[] OverlapBox(Vector3 center, Vector3 halfExtents, Quaternion rotation, AgesQueryFilter filter = default,
                                             AgesPhysicsWorld world = null) =>
            Overlap(Pick(world), AgesQuery.OverlapBox(center, halfExtents, rotation, filter));

        public static Component[] OverlapCapsule(Vector3 point1, Vector3 point2, float radius, AgesQueryFilter filter = default,
                                                 AgesPhysicsWorld world = null) =>
            Overlap(Pick(world), AgesQuery.OverlapCapsule(point1, point2, radius, filter));

        /// <summary>
        /// Runs many queries in a Burst job. Query i writes up to `hitsPerQuery` hits at
        /// hits[i * hitsPerQuery] and its count at counts[i] (bit 31 set: truncated).
        /// Complete the job before the next step; use Resolve to turn hits into components.
        /// </summary>
        public static JobHandle RaycastBatch(NativeArray<AgesPhysQuery> queries, NativeArray<AgesPhysHit> hits, NativeArray<uint> counts,
                                             int hitsPerQuery = 1, AgesPhysicsWorld world = null, JobHandle dependsOn = default,
                                             int minQueriesPerJob = 64)
        {
            world = Pick(world);
            if (world == null) throw new InvalidOperationException("there is no AGES physics world to query");
            if (hitsPerQuery < 1 || hits.Length < queries.Length * hitsPerQuery || counts.Length < queries.Length)
                throw new ArgumentException("hits needs queries.Length * hitsPerQuery elements, counts needs queries.Length");
            int chunk = Mathf.Max(1, minQueriesPerJob);
            var job = new QueryJob
            {
                chunk = chunk,
                total = queries.Length,
                batch = new AgesPhysQueryBatch
                {
                    world = world.Handle,
                    queries = new AgesCview { data = queries.GetUnsafeReadOnlyPtr(), count = (ulong)queries.Length, stride = (uint)sizeof(AgesPhysQuery) },
                    hits = new AgesView { data = hits.GetUnsafePtr(), count = (ulong)hits.Length, stride = (uint)sizeof(AgesPhysHit) },
                    counts = new AgesView { data = counts.GetUnsafePtr(), count = (ulong)counts.Length, stride = sizeof(uint) },
                    per_query_capacity = (uint)hitsPerQuery,
                },
                queries = queries,
                hits = hits,
                counts = counts,
            }.Schedule((queries.Length + chunk - 1) / chunk, 1, dependsOn);
            PhysSystem.Handle.AddDependency(job); // MAIN calls and swaps wait for it
            return job;
        }

        [BurstCompile]
        struct QueryJob : IJobParallelFor
        {
            public int chunk, total;
            [NativeDisableUnsafePtrRestriction] public AgesPhysQueryBatch batch;
            // Held so the job system tracks who reads and writes them.
            [ReadOnly] public NativeArray<AgesPhysQuery> queries;
            [NativeDisableParallelForRestriction] public NativeArray<AgesPhysHit> hits;
            [NativeDisableParallelForRestriction] public NativeArray<uint> counts;

            public void Execute(int index)
            {
                ref var slot = ref PhysShared.Slot.Data;
                var local = batch;
                int start = index * chunk;
                slot.api.query_range(slot.ctx, &local, (uint)start, (uint)Unity.Mathematics.math.min(total, start + chunk));
            }
        }
    }
}
