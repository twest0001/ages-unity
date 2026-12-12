// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.AI;
using H = Ages.Envq.AgesEnvqH;
using D = Ages.Envq.AgesEnvqDefsH;

namespace Ages.Envq
{
    /// <summary>
    /// Answers one round of host requests: traces and overlaps as physics command
    /// batches, navigation, volumes and host tests on the main thread. Also casts
    /// the line-of-sight checks of a perception update.
    /// </summary>
    internal sealed class RequestExecutor : IDisposable
    {
        // Hits kept per command, so that ignored entities can be skipped.
        const int MaxHits = 8;
        // How far a path end may be from the NavMesh, metres.
        const float PathSnap = 2f;

        NativeList<RaycastCommand> _rays;
        NativeList<SpherecastCommand> _spheres;
        NativeList<BoxcastCommand> _boxes;
        NativeList<CapsulecastCommand> _capsules;
        NativeList<OverlapSphereCommand> _overlapSpheres;
        NativeList<OverlapBoxCommand> _overlapBoxes;
        NativeList<OverlapCapsuleCommand> _overlapCapsules;
        // The request each command answers, by command index.
        NativeList<int> _rayRefs, _sphereRefs, _boxRefs, _capsuleRefs, _overlapSphereRefs, _overlapBoxRefs, _overlapCapsuleRefs;
        NativeList<RaycastHit> _rayHits, _sphereHits, _boxHits, _capsuleHits;
        NativeList<ColliderHit> _overlapSphereHits, _overlapBoxHits, _overlapCapsuleHits;
        NavMeshPath _path;
        readonly Vector3[] _corners = new Vector3[256];
        bool _created;

        /// <summary>Milliseconds spent in NavMesh calls since the last reset.</summary>
        public double NavMilliseconds;
        readonly System.Diagnostics.Stopwatch _navClock = new System.Diagnostics.Stopwatch();

        public static bool IsNavigation(int kind) =>
            kind == H.AGES_ENVQ_REQ_NAV_PROJECT || kind == H.AGES_ENVQ_REQ_NAV_RAYCAST ||
            kind == H.AGES_ENVQ_REQ_NAV_LEDGES || kind == H.AGES_ENVQ_REQ_PATH;

        void Create()
        {
            if (_created) return;
            _created = true;
            _rays = new NativeList<RaycastCommand>(Allocator.Persistent);
            _spheres = new NativeList<SpherecastCommand>(Allocator.Persistent);
            _boxes = new NativeList<BoxcastCommand>(Allocator.Persistent);
            _capsules = new NativeList<CapsulecastCommand>(Allocator.Persistent);
            _overlapSpheres = new NativeList<OverlapSphereCommand>(Allocator.Persistent);
            _overlapBoxes = new NativeList<OverlapBoxCommand>(Allocator.Persistent);
            _overlapCapsules = new NativeList<OverlapCapsuleCommand>(Allocator.Persistent);
            _rayRefs = new NativeList<int>(Allocator.Persistent);
            _sphereRefs = new NativeList<int>(Allocator.Persistent);
            _boxRefs = new NativeList<int>(Allocator.Persistent);
            _capsuleRefs = new NativeList<int>(Allocator.Persistent);
            _overlapSphereRefs = new NativeList<int>(Allocator.Persistent);
            _overlapBoxRefs = new NativeList<int>(Allocator.Persistent);
            _overlapCapsuleRefs = new NativeList<int>(Allocator.Persistent);
            _rayHits = new NativeList<RaycastHit>(Allocator.Persistent);
            _sphereHits = new NativeList<RaycastHit>(Allocator.Persistent);
            _boxHits = new NativeList<RaycastHit>(Allocator.Persistent);
            _capsuleHits = new NativeList<RaycastHit>(Allocator.Persistent);
            _overlapSphereHits = new NativeList<ColliderHit>(Allocator.Persistent);
            _overlapBoxHits = new NativeList<ColliderHit>(Allocator.Persistent);
            _overlapCapsuleHits = new NativeList<ColliderHit>(Allocator.Persistent);
            _path = new NavMeshPath();
        }

        public void Dispose()
        {
            if (!_created) return;
            _created = false;
            _rays.Dispose(); _spheres.Dispose(); _boxes.Dispose(); _capsules.Dispose();
            _overlapSpheres.Dispose(); _overlapBoxes.Dispose(); _overlapCapsules.Dispose();
            _rayRefs.Dispose(); _sphereRefs.Dispose(); _boxRefs.Dispose(); _capsuleRefs.Dispose();
            _overlapSphereRefs.Dispose(); _overlapBoxRefs.Dispose(); _overlapCapsuleRefs.Dispose();
            _rayHits.Dispose(); _sphereHits.Dispose(); _boxHits.Dispose(); _capsuleHits.Dispose();
            _overlapSphereHits.Dispose(); _overlapBoxHits.Dispose(); _overlapCapsuleHits.Dispose();
        }

        // ---- query requests -------------------------------------------------

        public void Execute(NativeArray<AgesEnvqHostRequest> requests, NativeArray<uint> counts, int slots, int capacity,
                            NativeArray<AgesEnvqHostResult> results)
        {
            Create();
            _rays.Clear(); _spheres.Clear(); _boxes.Clear(); _capsules.Clear();
            _overlapSpheres.Clear(); _overlapBoxes.Clear(); _overlapCapsules.Clear();
            _rayRefs.Clear(); _sphereRefs.Clear(); _boxRefs.Clear(); _capsuleRefs.Clear();
            _overlapSphereRefs.Clear(); _overlapBoxRefs.Clear(); _overlapCapsuleRefs.Clear();

            for (int s = 0; s < slots; s++)
            {
                int end = s * capacity + (int)counts[s];
                for (int i = s * capacity; i < end; i++)
                {
                    var q = requests[i];
                    results[i] = default;
                    switch (q.kind)
                    {
                        case H.AGES_ENVQ_REQ_TRACE_TEST:
                        case H.AGES_ENVQ_REQ_TRACE_HIT:
                            AddSweep(q, i);
                            break;
                        case H.AGES_ENVQ_REQ_OVERLAP:
                            AddOverlap(q, i);
                            break;
                        default:
                            results[i] = MainThread(q);
                            break;
                    }
                }
            }

            // Cleared first: Resize only zeroes the elements it adds.
            _rayHits.Clear(); _sphereHits.Clear(); _boxHits.Clear(); _capsuleHits.Clear();
            _overlapSphereHits.Clear(); _overlapBoxHits.Clear(); _overlapCapsuleHits.Clear();
            _rayHits.Resize(_rays.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _sphereHits.Resize(_spheres.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _boxHits.Resize(_boxes.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _capsuleHits.Resize(_capsules.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _overlapSphereHits.Resize(_overlapSpheres.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _overlapBoxHits.Resize(_overlapBoxes.Length * MaxHits, NativeArrayOptions.ClearMemory);
            _overlapCapsuleHits.Resize(_overlapCapsules.Length * MaxHits, NativeArrayOptions.ClearMemory);

            var jobs = default(JobHandle);
            if (_rays.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, RaycastCommand.ScheduleBatch(_rays.AsArray(), _rayHits.AsArray(), 8, MaxHits, default));
            if (_spheres.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, SpherecastCommand.ScheduleBatch(_spheres.AsArray(), _sphereHits.AsArray(), 4, MaxHits, default));
            if (_boxes.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, BoxcastCommand.ScheduleBatch(_boxes.AsArray(), _boxHits.AsArray(), 4, MaxHits, default));
            if (_capsules.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, CapsulecastCommand.ScheduleBatch(_capsules.AsArray(), _capsuleHits.AsArray(), 4, MaxHits, default));
            if (_overlapSpheres.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, OverlapSphereCommand.ScheduleBatch(_overlapSpheres.AsArray(), _overlapSphereHits.AsArray(), 4, MaxHits, default));
            if (_overlapBoxes.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, OverlapBoxCommand.ScheduleBatch(_overlapBoxes.AsArray(), _overlapBoxHits.AsArray(), 4, MaxHits, default));
            if (_overlapCapsules.Length > 0)
                jobs = JobHandle.CombineDependencies(jobs, OverlapCapsuleCommand.ScheduleBatch(_overlapCapsules.AsArray(), _overlapCapsuleHits.AsArray(), 4, MaxHits, default));
            jobs.Complete();

            ReadCasts(requests, results, _rayRefs, _rayHits);
            ReadCasts(requests, results, _sphereRefs, _sphereHits);
            ReadCasts(requests, results, _boxRefs, _boxHits);
            ReadCasts(requests, results, _capsuleRefs, _capsuleHits);
            ReadOverlaps(requests, results, _overlapSphereRefs, _overlapSphereHits);
            ReadOverlaps(requests, results, _overlapBoxRefs, _overlapBoxHits);
            ReadOverlaps(requests, results, _overlapCapsuleRefs, _overlapCapsuleHits);
        }

        static QueryParameters Parameters(in AgesEnvqHostRequest q, QueryTriggerInteraction triggers) =>
            new QueryParameters(unchecked((int)q.channel), false, triggers, false);

        // Request extents are x along the shape's forward, y to its side, z along up;
        // Unity's half extents are (side, up, forward).
        static Vector3 HalfExtents(in AgesEnvqHostRequest q) => new Vector3(q.extent.y, q.extent.z, q.extent.x);

        static void Capsule(in AgesEnvqHostRequest q, Vector3 center, out Vector3 p1, out Vector3 p2, out float radius)
        {
            radius = q.extent.x;
            var axis = Envq.Quat(q.rot) * Vector3.up * Mathf.Max(0f, q.extent.z - radius);
            p1 = center + axis;
            p2 = center - axis;
        }

        void AddSweep(in AgesEnvqHostRequest q, int i)
        {
            Vector3 a = Envq.Vec(q.a), delta = Envq.Vec(q.b) - a;
            float length = delta.magnitude;
            if (length < 1e-5f) return; // no sweep, no hit
            Vector3 dir = delta / length;
            var parameters = Parameters(q, QueryTriggerInteraction.Ignore);
            switch (q.shape)
            {
                case D.AGES_ENVQ_SHAPE_SPHERE:
                    _spheres.Add(new SpherecastCommand(a, q.extent.x, dir, parameters, length));
                    _sphereRefs.Add(i);
                    break;
                case D.AGES_ENVQ_SHAPE_BOX:
                    _boxes.Add(new BoxcastCommand(a, HalfExtents(q), Envq.Quat(q.rot), dir, parameters, length));
                    _boxRefs.Add(i);
                    break;
                case D.AGES_ENVQ_SHAPE_CAPSULE:
                    Capsule(q, a, out var p1, out var p2, out var r);
                    _capsules.Add(new CapsulecastCommand(p1, p2, r, dir, parameters, length));
                    _capsuleRefs.Add(i);
                    break;
                default:
                    _rays.Add(new RaycastCommand(a, dir, parameters, length));
                    _rayRefs.Add(i);
                    break;
            }
        }

        void AddOverlap(in AgesEnvqHostRequest q, int i)
        {
            Vector3 a = Envq.Vec(q.a);
            bool onlyBlocking = (q.flags & D.AGES_ENVQ_TRACE_ONLY_BLOCKING) != 0;
            var parameters = Parameters(q, onlyBlocking ? QueryTriggerInteraction.Ignore : QueryTriggerInteraction.Collide);
            switch (q.shape)
            {
                case D.AGES_ENVQ_OVERLAP_SPHERE:
                    _overlapSpheres.Add(new OverlapSphereCommand(a, q.extent.x, parameters));
                    _overlapSphereRefs.Add(i);
                    break;
                case D.AGES_ENVQ_OVERLAP_CAPSULE:
                    Capsule(q, a, out var p1, out var p2, out var r);
                    _overlapCapsules.Add(new OverlapCapsuleCommand(p1, p2, r, parameters));
                    _overlapCapsuleRefs.Add(i);
                    break;
                default:
                    _overlapBoxes.Add(new OverlapBoxCommand(a, HalfExtents(q), Envq.Quat(q.rot), parameters));
                    _overlapBoxRefs.Add(i);
                    break;
            }
        }

        static bool Ignored(ulong owner, in AgesEnvqHostRequest q) => owner != 0 && (owner == q.ignore_a || owner == q.ignore_b);

        static void ReadCasts(NativeArray<AgesEnvqHostRequest> requests, NativeArray<AgesEnvqHostResult> results,
                              NativeList<int> refs, NativeList<RaycastHit> hits)
        {
            for (int c = 0; c < refs.Length; c++)
            {
                int i = refs[c];
                var q = requests[i];
                float best = float.MaxValue;
                for (int k = 0; k < MaxHits; k++)
                {
                    var hit = hits[c * MaxHits + k];
                    if (EntityId.ToULong(hit.colliderEntityId) == 0) break;
                    if (Ignored(AgesQueryEntity.OwnerOf(hit.colliderEntityId), q)) continue;
                    best = Mathf.Min(best, hit.distance);
                }
                if (best == float.MaxValue) continue;
                Vector3 a = Envq.Vec(q.a);
                results[i] = new AgesEnvqHostResult { hit = 1, pos = Envq.Vec(a + (Envq.Vec(q.b) - a).normalized * best) };
            }
        }

        static void ReadOverlaps(NativeArray<AgesEnvqHostRequest> requests, NativeArray<AgesEnvqHostResult> results,
                                 NativeList<int> refs, NativeList<ColliderHit> hits)
        {
            for (int c = 0; c < refs.Length; c++)
            {
                int i = refs[c];
                var q = requests[i];
                for (int k = 0; k < MaxHits; k++)
                {
                    var hit = hits[c * MaxHits + k];
                    if (EntityId.ToULong(hit.entityId) == 0) break;
                    if (Ignored(AgesQueryEntity.OwnerOf(hit.entityId), q)) continue;
                    results[i] = new AgesEnvqHostResult { hit = 1, pos = q.a };
                    break;
                }
            }
        }

        // ---- main-thread requests -------------------------------------------

        AgesEnvqHostResult MainThread(in AgesEnvqHostRequest q)
        {
            Vector3 a = Envq.Vec(q.a), b = Envq.Vec(q.b);
            var r = new AgesEnvqHostResult { pos = q.a };
            switch (q.kind)
            {
                case H.AGES_ENVQ_REQ_VOLUME:
                    bool inside = AgesQueryVolumeSet.Contains(q.filter, a, (q.flags & H.AGES_ENVQ_REQF_COMPLEX_VOLUME) != 0, out bool empty);
                    r.hit = inside ? 1u : 0u;
                    if (empty) r.flags = H.AGES_ENVQ_RESF_SKIP;
                    return r;

                case H.AGES_ENVQ_REQ_HOST_TEST:
                    var test = AgesHostTest.Find(q.filter);
                    float value = 0f;
                    bool answered = false;
                    if (test != null)
                    {
                        try { answered = test.Evaluate(a, q.ignore_b == 0 ? null : AgesQueryEntity.Find(q.ignore_b), out value); }
                        catch (Exception e) { Debug.LogException(e); }
                    }
                    if (!answered) r.flags = H.AGES_ENVQ_RESF_SKIP;
                    else if ((q.flags & H.AGES_ENVQ_REQF_BOOL) != 0) r.hit = value > 0f ? 1u : 0u;
                    else r.value = value;
                    return r;
            }

            _navClock.Restart();
            r = Navigation(q, a, b, r);
            NavMilliseconds += _navClock.Elapsed.TotalMilliseconds;
            return r;
        }

        // NavMesh.Raycast needs its start on the mesh; the library's starts are context
        // positions, often above it.
        static Vector3 OnMesh(Vector3 p, int areas) =>
            NavMesh.SamplePosition(p, out var hit, PathSnap, areas) ? hit.position : p;

        AgesEnvqHostResult Navigation(in AgesEnvqHostRequest q, Vector3 a, Vector3 b, AgesEnvqHostResult r)
        {
            int areas = q.filter == 0 ? NavMesh.AllAreas : unchecked((int)q.filter);
            switch (q.kind)
            {
                case H.AGES_ENVQ_REQ_NAV_PROJECT:
                {
                    // extent: x, y horizontal, z along up.
                    float horizontal = Mathf.Max(q.extent.x, q.extent.y), vertical = q.extent.z;
                    float radius = Mathf.Max(0.01f, Mathf.Sqrt(horizontal * horizontal + vertical * vertical));
                    if (!NavMesh.SamplePosition(a, out var hit, radius, areas)) return r;
                    Vector3 d = hit.position - a;
                    if (new Vector2(d.x, d.z).magnitude > horizontal + 0.01f || Mathf.Abs(d.y) > vertical + 0.01f) return r;
                    r.hit = 1;
                    r.pos = Envq.Vec(hit.position);
                    return r;
                }
                case H.AGES_ENVQ_REQ_NAV_RAYCAST:
                {
                    bool blocked = NavMesh.Raycast(OnMesh(a, areas), b, out var hit, areas);
                    r.hit = blocked ? 1u : 0u;
                    r.pos = Envq.Vec(blocked ? hit.position : b);
                    return r;
                }
                case H.AGES_ENVQ_REQ_NAV_LEDGES:
                {
                    // As 5.9 RunRaycastsOnNavHitOnlyWalls: no navigation hit keeps the end
                    // point; on a hit, only a wall (geometry) keeps it, at the wall.
                    if (!NavMesh.Raycast(OnMesh(a, areas), b, out var hit, areas))
                    {
                        r.hit = 1;
                        r.pos = Envq.Vec(b);
                        return r;
                    }
                    // Lifted a little so that the line does not graze the floor.
                    Vector3 from = hit.position + Vector3.up * 0.05f;
                    var to = new Vector3(b.x, from.y, b.z);
                    if (Physics.Linecast(from, to, out var wall, Physics.DefaultRaycastLayers, QueryTriggerInteraction.Ignore))
                    {
                        r.hit = 1;
                        r.pos = Envq.Vec(new Vector3(wall.point.x, hit.position.y, wall.point.z));
                    }
                    return r;
                }
                case H.AGES_ENVQ_REQ_PATH:
                {
                    if (!NavMesh.SamplePosition(a, out var from, PathSnap, areas) ||
                        !NavMesh.SamplePosition(b, out var to, PathSnap, areas) ||
                        !NavMesh.CalculatePath(from.position, to.position, areas, _path) ||
                        _path.status != NavMeshPathStatus.PathComplete)
                        return r;
                    int n = _path.GetCornersNonAlloc(_corners);
                    float length = 0f;
                    for (int c = 1; c < n; c++) length += Vector3.Distance(_corners[c - 1], _corners[c]);
                    if (q.max_distance > 0f && length > q.max_distance) return r;
                    r.hit = 1;
                    // Unity does not report a path's area cost: cost and length are both the length.
                    r.value = length;
                    r.pos = Envq.Vec(to.position);
                    return r;
                }
            }
            return r;
        }

        // ---- line of sight ---------------------------------------------------

        public void ExecuteSight(NativeArray<AgesEnvqLosRequest> requests, int count, NativeArray<AgesEnvqLosResult> results)
        {
            Create();
            _rays.Clear();
            _rayRefs.Clear();
            for (int i = 0; i < count; i++)
            {
                var q = requests[i];
                results[i] = default;
                if ((q.flags & H.AGES_ENVQ_LOS_HOST_VISIBILITY) != 0)
                {
                    results[i] = HostSight(q);
                    continue;
                }
                Vector3 from = Envq.Vec(q.from), delta = Envq.Vec(q.to) - from;
                float length = delta.magnitude;
                if (length < 1e-5f) continue;
                int layers = q.channel == 0 ? Physics.DefaultRaycastLayers : unchecked((int)q.channel);
                _rays.Add(new RaycastCommand(from, delta / length,
                    new QueryParameters(layers, false, QueryTriggerInteraction.Ignore, false), length));
                _rayRefs.Add(i);
            }
            if (_rays.Length == 0) return;
            _rayHits.Clear();
            _rayHits.Resize(_rays.Length * MaxHits, NativeArrayOptions.ClearMemory);
            RaycastCommand.ScheduleBatch(_rays.AsArray(), _rayHits.AsArray(), 8, MaxHits, default).Complete();
            for (int c = 0; c < _rayRefs.Length; c++)
            {
                int i = _rayRefs[c];
                var q = requests[i];
                float best = float.MaxValue;
                ulong owner = 0;
                for (int k = 0; k < MaxHits; k++)
                {
                    var hit = _rayHits[c * MaxHits + k];
                    if (EntityId.ToULong(hit.colliderEntityId) == 0) break;
                    ulong o = AgesQueryEntity.OwnerOf(hit.colliderEntityId);
                    if (o != 0 && o == q.ignore_entity) continue;
                    if (hit.distance >= best) continue;
                    best = hit.distance;
                    owner = o;
                }
                if (best != float.MaxValue) results[i] = new AgesEnvqLosResult { hit = 1, hit_entity = owner };
            }
        }

        static AgesEnvqLosResult HostSight(in AgesEnvqLosRequest q)
        {
            var target = AgesQueryEntity.Find(q.target_entity);
            if (target == null || target.CanBeSeenFrom == null) return new AgesEnvqLosResult { hit = 1 };
            AgesVisibility v = default;
            try { v = target.CanBeSeenFrom(Envq.Vec(q.from)); }
            catch (Exception e) { Debug.LogException(e); }
            return new AgesEnvqLosResult
            {
                visible = v.visible ? 1u : 0u,
                seen_location = Envq.Vec(v.seenLocation),
                strength = v.strength,
            };
        }
    }
}
