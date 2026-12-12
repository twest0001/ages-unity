// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using Unity.Mathematics;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.AI;

namespace Ages.Move
{
    /// <summary>One query as the debugger shows it.</summary>
    public struct AgesQueryRecord
    {
        public AgesMoveQuery query;
        public AgesMoveQueryResult result;
        public int round;
        /// <summary>A later round asked the same slot something else: this one rested on a wrong guess.</summary>
        public bool discarded;
    }

    /// <summary>
    /// Runs one tick's query rounds with Unity's batched queries. All buffers are
    /// persistent and only grow, so a steady world allocates nothing per tick.
    /// </summary>
    sealed class QueryRunner : IDisposable
    {
        const int StepBatch = 8, ResolveBatch = 32;

        NativeArray<AgesMoveQuery> _slices, _queries;
        NativeArray<uint> _sliceCounts;
        NativeArray<QueryRef> _refs;
        NativeArray<CapsulecastCommand> _capsuleCasts;
        NativeArray<BoxcastCommand> _boxCasts;
        NativeArray<RaycastCommand> _rays;
        NativeArray<OverlapCapsuleCommand> _capsuleOverlaps;
        NativeArray<OverlapBoxCommand> _boxOverlaps;
        NativeArray<int> _navQueries, _counts, _error;
        NativeArray<RaycastHit> _capsuleCastHits, _boxCastHits, _rayHits;
        NativeArray<ColliderHit> _capsuleOverlapHits, _boxOverlapHits;
        NativeArray<Penetration> _capsulePenetrations, _boxPenetrations;
        NativeArray<CastFix> _capsuleFixes, _boxFixes;
        NativeArray<float4> _nav;
        NativeArray<AgesMoveQueryResult> _results;
        readonly ColliderCache _colliders = new ColliderCache();

        GameObject _probe;
        CapsuleCollider _probeCapsule;
        BoxCollider _probeBox;

        static readonly ProfilerMarker s_Step = new ProfilerMarker("Ages.Move.Step");
        static readonly ProfilerMarker s_Queries = new ProfilerMarker("Ages.Move.Queries");
        static readonly ProfilerMarker s_Convert = new ProfilerMarker("Ages.Move.Convert");
        static readonly ProfilerMarker s_Resolve = new ProfilerMarker("Ages.Move.Resolve");

        public ColliderCache Colliders => _colliders;

        public QueryRunner()
        {
            _counts = new NativeArray<int>(6, Allocator.Persistent);
            _error = new NativeArray<int>(1, Allocator.Persistent);
        }

        public void Dispose()
        {
            Release(ref _slices); Release(ref _queries); Release(ref _sliceCounts); Release(ref _refs);
            Release(ref _capsuleCasts); Release(ref _boxCasts); Release(ref _rays); Release(ref _capsuleOverlaps);
            Release(ref _boxOverlaps); Release(ref _navQueries); Release(ref _counts); Release(ref _error);
            Release(ref _capsuleCastHits); Release(ref _boxCastHits); Release(ref _rayHits);
            Release(ref _capsuleOverlapHits); Release(ref _boxOverlapHits);
            Release(ref _capsulePenetrations); Release(ref _boxPenetrations);
            Release(ref _capsuleFixes); Release(ref _boxFixes); Release(ref _nav); Release(ref _results);
            _colliders.Dispose();
            if (_probe != null) UnityEngine.Object.DestroyImmediate(_probe);
        }

        static void Release<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
        }

        void Reserve(int characters)
        {
            int per = (int)AgesMoveH.AGES_MOVE_MAX_QUERIES_PER_ROUND;
            int max = characters * per;
            AgesCore.Reserve(ref _slices, max);
            AgesCore.Reserve(ref _queries, max);
            AgesCore.Reserve(ref _sliceCounts, (characters + StepBatch - 1) / StepBatch);
        }

        void ReserveQueries(int n)
        {
            AgesCore.Reserve(ref _refs, n);
            AgesCore.Reserve(ref _capsuleCasts, n);
            AgesCore.Reserve(ref _boxCasts, n);
            AgesCore.Reserve(ref _rays, n);
            AgesCore.Reserve(ref _capsuleOverlaps, n);
            AgesCore.Reserve(ref _boxOverlaps, n);
            AgesCore.Reserve(ref _navQueries, n);
            AgesCore.Reserve(ref _nav, n);
            AgesCore.Reserve(ref _results, n);
            AgesCore.Reserve(ref _capsuleCastHits, n * ConvertJob.CastHits);
            AgesCore.Reserve(ref _boxCastHits, n * ConvertJob.CastHits);
            AgesCore.Reserve(ref _rayHits, n * ConvertJob.RayHits);
            AgesCore.Reserve(ref _capsuleOverlapHits, n * ConvertJob.OverlapHits);
            AgesCore.Reserve(ref _boxOverlapHits, n * ConvertJob.OverlapHits);
            AgesCore.Reserve(ref _capsulePenetrations, n * ConvertJob.OverlapHits);
            AgesCore.Reserve(ref _boxPenetrations, n * ConvertJob.OverlapHits);
            AgesCore.Reserve(ref _capsuleFixes, n * ConvertJob.CastHits);
            AgesCore.Reserve(ref _boxFixes, n * ConvertJob.CastHits);
        }

        /// <summary>Between tick_begin and tick_end: rounds until no query is left. Returns host batches.</summary>
        public unsafe int Run(AgesMoveWorld world, int characters, int maxRounds, bool characterCollision, long stamp,
                              List<AgesQueryRecord> record, ref int queryCount)
        {
            if (characters == 0) return 0;
            Reserve(characters);
            int batches = 0;
            int jobs = (characters + StepBatch - 1) / StepBatch;
            for (int round = 0; round < maxRounds; round++)
            {
                _error[0] = 0;
                using (s_Step.Auto())
                {
                    new StepJob
                    {
                        World = world, Round = (uint)round, Count = characters, BatchSize = StepBatch,
                        Slices = _slices, SliceCounts = _sliceCounts, Error = _error,
                    }.Schedule(jobs, 1).Complete();
                }
                AgesCore.Check(_error[0], "step_range");

                // Pack the slices in character order, as one call over them all would.
                int n = 0;
                int per = (int)AgesMoveH.AGES_MOVE_MAX_QUERIES_PER_ROUND;
                for (int b = 0; b < jobs; b++)
                {
                    int count = (int)_sliceCounts[b];
                    if (count == 0) continue;
                    NativeArray<AgesMoveQuery>.Copy(_slices, b * StepBatch * per, _queries, n, count);
                    n += count;
                }
                if (n == 0) break;
                batches++;
                queryCount += n;

                ReserveQueries(n);
                new BuildCommandsJob
                {
                    Queries = _queries, Count = n, Refs = _refs, CapsuleCasts = _capsuleCasts, BoxCasts = _boxCasts, Rays = _rays,
                    CapsuleOverlaps = _capsuleOverlaps, BoxOverlaps = _boxOverlaps, NavQueries = _navQueries, Counts = _counts,
                }.Schedule().Complete();

                using (s_Queries.Auto()) RunBatches();
                using (s_Convert.Auto())
                {
                    Prepare(n, stamp);
                    new ConvertJob
                    {
                        CharacterCollision = characterCollision ? (byte)1 : (byte)0, Queries = _queries, Refs = _refs,
                        CapsuleCastHits = _capsuleCastHits, BoxCastHits = _boxCastHits, RayHitsArray = _rayHits,
                        CapsuleOverlapHits = _capsuleOverlapHits, BoxOverlapHits = _boxOverlapHits,
                        CapsulePenetrations = _capsulePenetrations, BoxPenetrations = _boxPenetrations,
                        CapsuleFixes = _capsuleFixes, BoxFixes = _boxFixes, Colliders = _colliders.Map, Nav = _nav, Results = _results,
                    }.Schedule(n, 16).Complete();
                }
                if (record != null) Record(record, n, round);
                using (s_Resolve.Auto())
                {
                    new ResolveJob
                    {
                        World = world, Count = n, BatchSize = ResolveBatch, Queries = _queries, Results = _results, Error = _error,
                    }.Schedule((n + ResolveBatch - 1) / ResolveBatch, 1).Complete();
                }
                AgesCore.Check(_error[0], "resolve_range");
            }
            return batches;
        }

        static void Record(List<AgesQueryRecord> record, AgesQueryRecord r)
        {
            for (int i = 0; i < record.Count; i++)
            {
                var old = record[i];
                if (old.query.character.id != r.query.character.id || old.query.slot != r.query.slot || old.discarded) continue;
                old.discarded = true;
                record[i] = old;
            }
            record.Add(r);
        }

        void Record(List<AgesQueryRecord> record, int n, int round)
        {
            for (int i = 0; i < n; i++)
                Record(record, new AgesQueryRecord { query = _queries[i], result = _results[i], round = round });
        }

        void RunBatches()
        {
            int capsule = _counts[0], box = _counts[1], ray = _counts[2], capsuleOverlap = _counts[3], boxOverlap = _counts[4];
            var jobs = default(JobHandle);
            if (capsule > 0)
                jobs = JobHandle.CombineDependencies(jobs, CapsulecastCommand.ScheduleBatch(_capsuleCasts.GetSubArray(0, capsule),
                    _capsuleCastHits.GetSubArray(0, capsule * ConvertJob.CastHits), 4, ConvertJob.CastHits, default));
            if (box > 0)
                jobs = JobHandle.CombineDependencies(jobs, BoxcastCommand.ScheduleBatch(_boxCasts.GetSubArray(0, box),
                    _boxCastHits.GetSubArray(0, box * ConvertJob.CastHits), 4, ConvertJob.CastHits, default));
            if (ray > 0)
                jobs = JobHandle.CombineDependencies(jobs, RaycastCommand.ScheduleBatch(_rays.GetSubArray(0, ray),
                    _rayHits.GetSubArray(0, ray * ConvertJob.RayHits), 8, ConvertJob.RayHits, default));
            if (capsuleOverlap > 0)
                jobs = JobHandle.CombineDependencies(jobs, OverlapCapsuleCommand.ScheduleBatch(_capsuleOverlaps.GetSubArray(0, capsuleOverlap),
                    _capsuleOverlapHits.GetSubArray(0, capsuleOverlap * ConvertJob.OverlapHits), 4, ConvertJob.OverlapHits, default));
            if (boxOverlap > 0)
                jobs = JobHandle.CombineDependencies(jobs, OverlapBoxCommand.ScheduleBatch(_boxOverlaps.GetSubArray(0, boxOverlap),
                    _boxOverlapHits.GetSubArray(0, boxOverlap * ConvertJob.OverlapHits), 4, ConvertJob.OverlapHits, default));
            jobs.Complete();
        }

        // ------------------------------------------------------------------
        // Main thread: what only managed physics calls can answer. Collider
        // lookups, penetration depth for initial overlaps, face normals of meshes
        // and NavMesh projection.

        void Prepare(int n, long stamp)
        {
            EnsureProbe();
            for (int i = 0; i < n; i++)
            {
                var q = _queries[i];
                var r = _refs[i];
                Vector3 start = q.start.ToUnity(), delta = q.end.ToUnity() - start;
                Vector3 dir = delta.sqrMagnitude > 1e-12f ? delta.normalized : Vector3.zero;
                Quaternion rotation = q.rotation.ToUnity();
                bool box = q.kind == AgesMoveH.AGES_MOVE_QUERY_SWEEP_BOX;
                if (r.overlap >= 0)
                {
                    var hits = box ? _boxOverlapHits : _capsuleOverlapHits;
                    var penetrations = box ? _boxPenetrations : _capsulePenetrations;
                    for (int k = 0; k < ConvertJob.OverlapHits; k++)
                    {
                        int at = r.overlap * ConvertJob.OverlapHits + k;
                        ulong id = EntityId.ToULong(hits[at].entityId);
                        if (id == 0) break;
                        penetrations[at] = Penetrate(q, box, start, rotation, id, _colliders.Touch(id, stamp));
                    }
                }
                if (r.cast < 0) continue;
                if (q.kind == AgesMoveH.AGES_MOVE_QUERY_LINE)
                {
                    for (int k = 0; k < ConvertJob.RayHits; k++)
                    {
                        ulong id = EntityId.ToULong(_rayHits[r.cast * ConvertJob.RayHits + k].colliderEntityId);
                        if (id == 0) break;
                        _colliders.Touch(id, stamp);
                    }
                    continue;
                }
                var casts = box ? _boxCastHits : _capsuleCastHits;
                var fixes = box ? _boxFixes : _capsuleFixes;
                for (int k = 0; k < ConvertJob.CastHits; k++)
                {
                    int at = r.cast * ConvertJob.CastHits + k;
                    var hit = casts[at];
                    ulong id = EntityId.ToULong(hit.colliderEntityId);
                    if (id == 0) break;
                    var collider = _colliders.Touch(id, stamp);
                    fixes[at] = default;
                    if (collider == null) continue;
                    if (hit.distance <= 0f)
                        fixes[at] = Touching(collider, start, dir, rotation * Vector3.up);
                    else if (collider is MeshCollider)
                        fixes[at] = MeshFace(collider, hit.point, hit.normal, dir);
                }
            }

            for (int j = 0; j < _counts[5]; j++)
            {
                var q = _queries[_navQueries[j]];
                Vector3 at = q.start.ToUnity();
                Vector3 extent = q.box_half.ToUnity();
                bool found = NavMesh.SamplePosition(at, out var nav, Mathf.Max(0.01f, extent.magnitude), NavMesh.AllAreas);
                _nav[j] = found ? new float4(nav.position, 1f) : float4.zero;
            }
        }

        // Collider.ClosestPoint works on these only (not on terrain or concave meshes).
        static bool HasClosestPoint(Collider c) =>
            c is BoxCollider || c is SphereCollider || c is CapsuleCollider || c is MeshCollider mesh && mesh.convex;

        /// <summary>Unity reports distance 0 for a shape touching at the start without telling the normal.</summary>
        static CastFix Touching(Collider collider, Vector3 start, Vector3 dir, Vector3 up)
        {
            Vector3 closest = HasClosestPoint(collider) ? collider.ClosestPoint(start) : collider.ClosestPointOnBounds(start);
            Vector3 normal = start - closest - Vector3.Project(start - closest, up) * 0.5f;
            if (normal.sqrMagnitude < 1e-10f) normal = -dir;
            normal.Normalize();
            // Touching and moving away or along is not a hit.
            if (Vector3.Dot(normal, dir) > -1e-4f) return new CastFix { flags = 4 };
            return new CastFix { flags = 1, normal = normal };
        }

        /// <summary>A mesh sweep on an edge reports the contact normal: find the face most against the sweep.</summary>
        static CastFix MeshFace(Collider collider, Vector3 point, Vector3 contact, Vector3 dir)
        {
            Vector3 inward = -Vector3.ProjectOnPlane(contact, dir);
            if (inward.sqrMagnitude > 1e-8f) inward.Normalize();
            else inward = Vector3.zero;
            var ray = new Ray(point - dir * 0.02f + inward * 0.002f, dir);
            return collider.Raycast(ray, out var hit, 0.05f) && Vector3.Dot(hit.normal, contact) > 0f
                ? new CastFix { flags = 2, impactNormal = hit.normal }
                : default;
        }

        Penetration Penetrate(in AgesMoveQuery q, bool box, Vector3 start, Quaternion rotation, ulong id, Collider other)
        {
            var result = default(Penetration);
            if (other == null) return result;
            Collider probe;
            if (box)
            {
                _probeBox.size = q.box_half.ToUnity() * 2f;
                probe = _probeBox;
            }
            else
            {
                _probeCapsule.radius = q.radius;
                _probeCapsule.height = q.half_height * 2f;
                probe = _probeCapsule;
            }
            var t = other.transform;
            if (!Physics.ComputePenetration(probe, start, rotation, other, t.position, t.rotation, out var normal, out float depth))
                return result;
            if (depth <= 1e-5f) return result;
            Vector3 point = HasClosestPoint(other) ? other.ClosestPoint(start) : start - normal * (q.radius - depth);
            Vector3 impact = normal;
            if (_colliders.Map.TryGetValue(id, out var info) && info.shape == ColliderShape.Box)
            {
                // Most aligned with the push-out direction among the faces at the point.
                impact = info.FaceNormal(point, -normal, normal);
            }
            result.valid = 1;
            result.depth = depth;
            result.normal = normal;
            result.point = point;
            result.impactNormal = impact;
            return result;
        }

        void EnsureProbe()
        {
            if (_probe != null) return;
            // Triggers are never hit by the queries, but ComputePenetration takes them.
            _probe = new GameObject("AGES penetration probe") { hideFlags = HideFlags.HideAndDontSave, layer = 2 };
            _probe.transform.position = new Vector3(0, -100000f, 0);
            _probeCapsule = _probe.AddComponent<CapsuleCollider>();
            _probeCapsule.isTrigger = true;
            _probeBox = _probe.AddComponent<BoxCollider>();
            _probeBox.isTrigger = true;
        }
    }
}
