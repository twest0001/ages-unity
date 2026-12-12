// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// A bounding-volume tree over an AgesMesh for ray, closest-point and inside-outside
    /// queries, in batches. Build it again after the mesh changes. Queries neither
    /// allocate nor copy: results are written into your arrays.
    /// </summary>
    public sealed unsafe class AgesSpatial : IDisposable
    {
        internal AgesGeomSpatial handle;
        internal JobHandle writer, readers;
        NativeArray<int> _status;

        public AgesMesh Mesh { get; }
        public bool SupportsWinding { get; }
        public bool IsValid => handle.id != 0;

        public AgesSpatial(AgesMesh mesh, bool winding = false)
        {
            if (mesh == null) throw new ArgumentNullException(nameof(mesh));
            mesh.Complete();
            Mesh = mesh;
            SupportsWinding = winding;
            handle = GeomSystem.CreateSpatial(mesh.handle, winding ? AgesGeomH.AGES_GEOM_SPATIAL_WINDING : 0u);
            mesh.spatials.Add(this);
            _status = new NativeArray<int>(1, Allocator.Persistent);
        }

        /// <summary>Builds (or rebuilds) the tree for the mesh's current contents, on this thread.</summary>
        public void Build()
        {
            Complete();
            Mesh.CompleteWriter();
            var h = GeomSystem.Open();
            Mesh.Check(h.Api.spatial_build(h.Context, handle, null), "spatial_build");
        }

        /// <summary>Builds on a worker thread; queries scheduled afterwards wait for it.</summary>
        public JobHandle ScheduleBuild(JobHandle dependsOn = default)
        {
            ThrowIfDisposed();
            GeomSystem.Open();
            var job = new BuildJob { Spatial = handle, Status = _status };
            var after = JobHandle.CombineDependencies(JobHandle.CombineDependencies(Mesh.writer, writer, readers), dependsOn);
            var h = job.Schedule(after);
            writer = h;
            readers = default;
            Mesh.readers = JobHandle.CombineDependencies(Mesh.readers, h);
            GeomSystem.Track(h);
            return h;
        }

        // ---- queries on this thread ----------------------------------------------

        /// <summary>Nearest hit of each ray (or any hit, which is cheaper). hits[i].triangle is -1 for a miss.</summary>
        public void Raycast(NativeArray<AgesGeomRay> rays, NativeArray<AgesGeomRayHit> hits, bool any = false,
                            AgesTransform? worldFromMesh = null)
        {
            CheckLengths(rays.Length, hits.Length);
            Now(any ? AgesGeomH.AGES_GEOM_QUERY_RAY_ANY : AgesGeomH.AGES_GEOM_QUERY_RAY_NEAREST, AgesCore.ReadView(rays),
                AgesCore.View(hits), worldFromMesh);
        }

        public void ClosestPoints(NativeArray<AgesGeomPointQuery> points, NativeArray<AgesGeomClosest> results,
                                  AgesTransform? worldFromMesh = null)
        {
            CheckLengths(points.Length, results.Length);
            Now(AgesGeomH.AGES_GEOM_QUERY_CLOSEST_POINT, AgesCore.ReadView(points), AgesCore.View(results), worldFromMesh);
        }

        /// <summary>Winding number at each point: above 0.5 is inside. Needs winding support.</summary>
        public void Winding(NativeArray<Vector3> points, NativeArray<float> results, AgesTransform? worldFromMesh = null)
        {
            CheckLengths(points.Length, results.Length);
            Now(AgesGeomH.AGES_GEOM_QUERY_WINDING, AgesCore.ReadView(points), AgesCore.View(results), worldFromMesh);
        }

        void Now(int kind, AgesCview input, AgesView output, AgesTransform? world)
        {
            ThrowIfDisposed();
            writer.Complete();
            Mesh.CompleteWriter();
            if (input.count == 0) return;
            var h = GeomSystem.Open();
            AgesTransform t = world.GetValueOrDefault();
            var batch = Batch(handle, kind, input, output, world.HasValue ? &t : null);
            Mesh.Check(h.Api.query_range(h.Context, &batch, 0, (uint)input.count, (uint)JobsUtility.ThreadIndex), "query_range");
        }

        // ---- queries as jobs -----------------------------------------------------

        public JobHandle ScheduleRaycasts(NativeArray<AgesGeomRay> rays, NativeArray<AgesGeomRayHit> hits, bool any = false,
                                          AgesTransform? worldFromMesh = null, int batchSize = 64, JobHandle dependsOn = default)
        {
            CheckLengths(rays.Length, hits.Length);
            var job = new RaycastJob
            {
                Query = Query(any ? AgesGeomH.AGES_GEOM_QUERY_RAY_ANY : AgesGeomH.AGES_GEOM_QUERY_RAY_NEAREST, rays.Length,
                              batchSize, worldFromMesh),
                Rays = rays,
                Hits = hits,
            };
            return Scheduled(job.Schedule(job.Query.Batches, 1, Before(dependsOn)));
        }

        public JobHandle ScheduleClosestPoints(NativeArray<AgesGeomPointQuery> points, NativeArray<AgesGeomClosest> results,
                                               AgesTransform? worldFromMesh = null, int batchSize = 64,
                                               JobHandle dependsOn = default)
        {
            CheckLengths(points.Length, results.Length);
            var job = new ClosestJob
            {
                Query = Query(AgesGeomH.AGES_GEOM_QUERY_CLOSEST_POINT, points.Length, batchSize, worldFromMesh),
                Points = points,
                Results = results,
            };
            return Scheduled(job.Schedule(job.Query.Batches, 1, Before(dependsOn)));
        }

        public JobHandle ScheduleWinding(NativeArray<Vector3> points, NativeArray<float> results,
                                         AgesTransform? worldFromMesh = null, int batchSize = 64, JobHandle dependsOn = default)
        {
            CheckLengths(points.Length, results.Length);
            var job = new WindingJob
            {
                Query = Query(AgesGeomH.AGES_GEOM_QUERY_WINDING, points.Length, batchSize, worldFromMesh),
                Points = points,
                Results = results,
            };
            return Scheduled(job.Schedule(job.Query.Batches, 1, Before(dependsOn)));
        }

        /// <summary>First error a scheduled query or build reported, or 0.</summary>
        public int JobError
        {
            get
            {
                Complete();
                return _status[0];
            }
        }

        public void ClearJobError()
        {
            Complete();
            _status[0] = 0;
        }

        static void CheckLengths(int input, int output)
        {
            if (output < input) throw new ArgumentException($"the output holds {output} results for {input} queries");
        }

        QueryData Query(int kind, int count, int batchSize, AgesTransform? world)
        {
            ThrowIfDisposed();
            GeomSystem.Open();
            batchSize = Math.Max(1, batchSize);
            return new QueryData
            {
                Spatial = handle,
                Kind = kind,
                Count = count,
                BatchSize = batchSize,
                HasWorld = world.HasValue ? 1 : 0,
                World = world.GetValueOrDefault(),
                Status = _status,
            };
        }

        JobHandle Before(JobHandle dependsOn) => JobHandle.CombineDependencies(Mesh.writer, writer, dependsOn);

        JobHandle Scheduled(JobHandle job)
        {
            readers = JobHandle.CombineDependencies(readers, job);
            Mesh.readers = JobHandle.CombineDependencies(Mesh.readers, job);
            GeomSystem.Track(job);
            return job;
        }

        static AgesGeomQueryBatch Batch(AgesGeomSpatial spatial, int kind, AgesCview input, AgesView output, AgesTransform* world) =>
            new AgesGeomQueryBatch
            {
                size = (uint)sizeof(AgesGeomQueryBatch),
                version = AgesGeomH.AGES_GEOM_QUERY_BATCH_VERSION,
                kind = kind,
                spatial = spatial,
                world_from_mesh = world,
                input = input,
                output = output,
            };

        struct QueryData
        {
            public AgesGeomSpatial Spatial;
            public int Kind, Count, BatchSize, HasWorld;
            public AgesTransform World;
            [NativeDisableContainerSafetyRestriction] public NativeArray<int> Status;

            public int Batches => (Count + BatchSize - 1) / BatchSize;

            public void Run(int index, AgesCview input, AgesView output, int thread)
            {
                ref var slot = ref GeomShared.Slot.Data;
                AgesTransform world = World;
                var batch = Batch(Spatial, Kind, input, output, HasWorld != 0 ? &world : null);
                int begin = index * BatchSize;
                int end = Math.Min(Count, begin + BatchSize);
                int r = slot.api.query_range(slot.ctx, &batch, (uint)begin, (uint)end, (uint)thread);
                if (r < 0) Status[0] = r;
            }
        }

        [BurstCompile(CompileSynchronously = true)]
        struct RaycastJob : IJobParallelFor
        {
            public QueryData Query;
            [ReadOnly] public NativeArray<AgesGeomRay> Rays;
            [NativeDisableParallelForRestriction] public NativeArray<AgesGeomRayHit> Hits;
            [NativeSetThreadIndex] int _thread;
            public void Execute(int i) => Query.Run(i, AgesCore.ReadView(Rays), AgesCore.View(Hits), _thread);
        }

        [BurstCompile(CompileSynchronously = true)]
        struct ClosestJob : IJobParallelFor
        {
            public QueryData Query;
            [ReadOnly] public NativeArray<AgesGeomPointQuery> Points;
            [NativeDisableParallelForRestriction] public NativeArray<AgesGeomClosest> Results;
            [NativeSetThreadIndex] int _thread;
            public void Execute(int i) => Query.Run(i, AgesCore.ReadView(Points), AgesCore.View(Results), _thread);
        }

        [BurstCompile(CompileSynchronously = true)]
        struct WindingJob : IJobParallelFor
        {
            public QueryData Query;
            [ReadOnly] public NativeArray<Vector3> Points;
            [NativeDisableParallelForRestriction] public NativeArray<float> Results;
            [NativeSetThreadIndex] int _thread;
            public void Execute(int i) => Query.Run(i, AgesCore.ReadView(Points), AgesCore.View(Results), _thread);
        }

        [BurstCompile(CompileSynchronously = true)]
        struct BuildJob : IJob
        {
            public AgesGeomSpatial Spatial;
            [NativeDisableContainerSafetyRestriction] public NativeArray<int> Status;

            public void Execute()
            {
                ref var slot = ref GeomShared.Slot.Data;
                int r = slot.api.spatial_build(slot.ctx, Spatial, null);
                if (r < 0) Status[0] = r;
            }
        }

        /// <summary>Waits for every job that uses this tree.</summary>
        public void Complete()
        {
            ThrowIfDisposed();
            JobHandle.CombineDependencies(writer, readers).Complete();
            writer = default;
            readers = default;
        }

        void ThrowIfDisposed()
        {
            if (handle.id == 0) throw new ObjectDisposedException(nameof(AgesSpatial));
        }

        public void Dispose()
        {
            if (handle.id == 0) return;
            Complete();
            ulong id = handle.id;
            handle = default;
            Mesh.spatials.Remove(this);
            if (_status.IsCreated) _status.Dispose();
            GeomSystem.DestroySpatial(id);
        }
    }
}
