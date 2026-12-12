// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The jobs of one query round (docs/systems/move/DESIGN.md sections 5.3 and 10.1).
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Move
{
    /// <summary>Where one query went: indexes into the command arrays, -1 = none.</summary>
    struct QueryRef
    {
        public int cast;
        public int overlap;
        public int nav;
    }

    /// <summary>Extra data the main thread computes for one overlap result (ComputePenetration).</summary>
    struct Penetration
    {
        public float3 normal, point, impactNormal;
        public float depth;
        public byte valid;
    }

    /// <summary>Main-thread corrections to one sweep hit.</summary>
    struct CastFix
    {
        public float3 normal, impactNormal;
        public byte flags; // 1: use normal, 2: use impactNormal, 4: drop
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct StepJob : IJobParallelFor
    {
        public AgesMoveWorld World;
        public uint Round;
        public int Count, BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<AgesMoveQuery> Slices;
        [NativeDisableParallelForRestriction] public NativeArray<uint> SliceCounts;
        [NativeDisableParallelForRestriction] public NativeArray<int> Error;

        public void Execute(int batch)
        {
            ref var slot = ref MoveShared.Slot.Data;
            int begin = batch * BatchSize;
            int end = math.min(Count, begin + BatchSize);
            int per = (int)AgesMoveH.AGES_MOVE_MAX_QUERIES_PER_ROUND;
            var view = new AgesView
            {
                data = (AgesMoveQuery*)Slices.GetUnsafePtr() + begin * per,
                count = (ulong)((end - begin) * per),
                stride = (uint)sizeof(AgesMoveQuery),
            };
            var packet = new AgesMoveStepPacket { world = World, round = Round, queries = &view };
            uint written = 0;
            int r = slot.api.step_range(slot.ctx, &packet, (uint)begin, (uint)end, &written);
            SliceCounts[batch] = r < 0 ? 0 : written;
            if (r < 0) Error[0] = r;
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    struct BuildCommandsJob : IJob
    {
        [ReadOnly] public NativeArray<AgesMoveQuery> Queries;
        public int Count;
        public int HitMultipleFaces;
        public NativeArray<QueryRef> Refs;
        public NativeArray<CapsulecastCommand> CapsuleCasts;
        public NativeArray<BoxcastCommand> BoxCasts;
        public NativeArray<RaycastCommand> Rays;
        public NativeArray<OverlapCapsuleCommand> CapsuleOverlaps;
        public NativeArray<OverlapBoxCommand> BoxOverlaps;
        public NativeArray<int> NavQueries;
        /// <summary>[capsule casts, box casts, rays, capsule overlaps, box overlaps, nav]</summary>
        public NativeArray<int> Counts;

        public void Execute()
        {
            for (int c = 0; c < 6; c++) Counts[c] = 0;
            for (int i = 0; i < Count; i++)
            {
                var q = Queries[i];
                var r = new QueryRef { cast = -1, overlap = -1, nav = -1 };
                var parameters = new QueryParameters((int)q.channel, false, QueryTriggerInteraction.Ignore, false);
                float3 start = new float3(q.start.x, q.start.y, q.start.z);
                float3 delta = new float3(q.end.x, q.end.y, q.end.z) - start;
                float length = math.length(delta);
                Vector3 direction = length > 1e-6f ? (Vector3)(delta / length) : Vector3.down;
                var rotation = new quaternion(q.rotation.x, q.rotation.y, q.rotation.z, q.rotation.w);
                switch (q.kind)
                {
                    case AgesMoveH.AGES_MOVE_QUERY_SWEEP_CAPSULE:
                    case AgesMoveH.AGES_MOVE_QUERY_OVERLAP:
                    {
                        float3 axis = math.mul(rotation, new float3(0, 1, 0)) * math.max(0f, q.half_height - q.radius);
                        if (q.kind == AgesMoveH.AGES_MOVE_QUERY_SWEEP_CAPSULE && length > 1e-6f)
                        {
                            r.cast = Counts[0];
                            CapsuleCasts[Counts[0]++] = new CapsulecastCommand((Vector3)(start + axis), (Vector3)(start - axis),
                                q.radius, direction, parameters, length);
                        }
                        r.overlap = Counts[3];
                        CapsuleOverlaps[Counts[3]++] = new OverlapCapsuleCommand((Vector3)(start + axis), (Vector3)(start - axis),
                            q.radius, parameters);
                        break;
                    }
                    case AgesMoveH.AGES_MOVE_QUERY_SWEEP_BOX:
                    {
                        var half = new Vector3(q.box_half.x, q.box_half.y, q.box_half.z);
                        if (length > 1e-6f)
                        {
                            r.cast = Counts[1];
                            BoxCasts[Counts[1]++] = new BoxcastCommand((Vector3)start, half, (Quaternion)rotation, direction, parameters, length);
                        }
                        r.overlap = Counts[4];
                        BoxOverlaps[Counts[4]++] = new OverlapBoxCommand((Vector3)start, half, (Quaternion)rotation, parameters);
                        break;
                    }
                    case AgesMoveH.AGES_MOVE_QUERY_LINE:
                        if (length > 1e-6f)
                        {
                            r.cast = Counts[2];
                            Rays[Counts[2]++] = new RaycastCommand((Vector3)start, direction, parameters, length);
                        }
                        break;
                    case AgesMoveH.AGES_MOVE_QUERY_NAV_PROJECT:
                        r.nav = Counts[5];
                        NavQueries[Counts[5]++] = i;
                        break;
                }
                Refs[i] = r;
            }
        }
    }

    /// <summary>
    /// Fills one result per query: every initial overlap, then the first blocking
    /// hit, as the header specifies. The library picks among them.
    /// </summary>
    [BurstCompile(CompileSynchronously = true)]
    unsafe struct ConvertJob : IJobParallelFor
    {
        public const int CastHits = 8, OverlapHits = 8, RayHits = 4;
        const int MaxHits = (int)AgesMoveH.AGES_MOVE_MAX_HITS;

        public byte CharacterCollision;
        [ReadOnly] public NativeArray<AgesMoveQuery> Queries;
        [ReadOnly] public NativeArray<QueryRef> Refs;
        [ReadOnly] public NativeArray<RaycastHit> CapsuleCastHits, BoxCastHits, RayHitsArray;
        [ReadOnly] public NativeArray<ColliderHit> CapsuleOverlapHits, BoxOverlapHits;
        [ReadOnly] public NativeArray<Penetration> CapsulePenetrations, BoxPenetrations;
        [ReadOnly] public NativeArray<CastFix> CapsuleFixes, BoxFixes;
        [ReadOnly] public NativeHashMap<ulong, ColliderInfo> Colliders;
        [ReadOnly] public NativeArray<float4> Nav; // xyz position, w 1 = found
        public NativeArray<AgesMoveQueryResult> Results;

        public void Execute(int i)
        {
            var q = Queries[i];
            var r = Refs[i];
            var result = default(AgesMoveQueryResult);
            var hits = &result.hits_0;
            float3 start = new float3(q.start.x, q.start.y, q.start.z);
            float3 delta = new float3(q.end.x, q.end.y, q.end.z) - start;
            float length = math.length(delta);
            float3 dir = length > 1e-6f ? delta / length : float3.zero;

            if (q.kind == AgesMoveH.AGES_MOVE_QUERY_SWEEP_CAPSULE)
                Sweep(ref result, hits, q, r, start, dir, length, CapsuleCastHits, CapsuleOverlapHits, CapsulePenetrations, CapsuleFixes);
            else if (q.kind == AgesMoveH.AGES_MOVE_QUERY_SWEEP_BOX)
                Sweep(ref result, hits, q, r, start, dir, length, BoxCastHits, BoxOverlapHits, BoxPenetrations, BoxFixes);
            else if (q.kind == AgesMoveH.AGES_MOVE_QUERY_OVERLAP)
            {
                for (int k = 0; k < OverlapHits; k++)
                {
                    ulong id = EntityId.ToULong(CapsuleOverlapHits[r.overlap * OverlapHits + k].entityId);
                    if (id == 0) break;
                    if (Ignored(id, q.character.id) || CapsulePenetrations[r.overlap * OverlapHits + k].valid == 0) continue;
                    result.flags |= AgesMoveH.AGES_MOVE_RESULT_OVERLAP_BLOCKED;
                    break;
                }
            }
            else if (q.kind == AgesMoveH.AGES_MOVE_QUERY_LINE && r.cast >= 0)
            {
                int best = -1;
                for (int k = 0; k < RayHits; k++)
                {
                    var hit = RayHitsArray[r.cast * RayHits + k];
                    ulong id = EntityId.ToULong(hit.colliderEntityId);
                    if (id == 0) break;
                    if (Ignored(id, q.character.id)) continue;
                    if (best < 0 || hit.distance < RayHitsArray[r.cast * RayHits + best].distance) best = k;
                }
                if (best >= 0)
                {
                    var hit = RayHitsArray[r.cast * RayHits + best];
                    var h = Blocking(EntityId.ToULong(hit.colliderEntityId));
                    float3 n = hit.normal;
                    float t = math.saturate(hit.distance / length);
                    h.time = t;
                    h.distance = hit.distance;
                    h.location = V(start + delta * t);
                    h.impact_point = V(hit.point);
                    h.normal = V(n);
                    h.impact_normal = V(n);
                    hits[0] = h;
                    result.hit_count = 1;
                }
            }
            else if (q.kind == AgesMoveH.AGES_MOVE_QUERY_NAV_PROJECT && Nav[r.nav].w > 0)
            {
                result.flags |= AgesMoveH.AGES_MOVE_RESULT_NAV_FOUND;
                var h = new AgesMoveHit { flags = AgesMoveH.AGES_MOVE_HIT_BLOCKING, location = V(Nav[r.nav].xyz) };
                h.impact_point = h.location;
                h.normal = h.impact_normal = new AgesVec3 { y = 1 };
                hits[0] = h;
                result.hit_count = 1;
            }
            Results[i] = result;
        }

        void Sweep(ref AgesMoveQueryResult result, AgesMoveHit* hits, in AgesMoveQuery q, in QueryRef r, float3 start, float3 dir,
                   float length, NativeArray<RaycastHit> casts, NativeArray<ColliderHit> overlaps,
                   NativeArray<Penetration> penetrations, NativeArray<CastFix> fixes)
        {
            // The closest hit that did not start penetrating.
            int best = -1;
            float bestDistance = float.MaxValue;
            if (r.cast >= 0)
            {
                for (int k = 0; k < CastHits; k++)
                {
                    int at = r.cast * CastHits + k;
                    var hit = casts[at];
                    ulong id = EntityId.ToULong(hit.colliderEntityId);
                    if (id == 0) break;
                    if (k == CastHits - 1) result.flags |= AgesMoveH.AGES_MOVE_RESULT_TRUNCATED; // every slot used
                    if (Ignored(id, q.character.id) || (fixes[at].flags & 4) != 0 || hit.distance >= bestDistance) continue;
                    if (Penetrates(id, r.overlap, overlaps, penetrations)) continue;
                    best = at;
                    bestDistance = hit.distance;
                }
            }

            int count = 0;
            int room = best >= 0 ? MaxHits - 1 : MaxHits;
            for (int k = 0; k < OverlapHits; k++)
            {
                int at = r.overlap * OverlapHits + k;
                ulong id = EntityId.ToULong(overlaps[at].entityId);
                if (id == 0) break;
                var p = penetrations[at];
                if (p.valid == 0 || Ignored(id, q.character.id)) continue;
                if (count == room)
                {
                    result.flags |= AgesMoveH.AGES_MOVE_RESULT_TRUNCATED;
                    break;
                }
                var h = Blocking(id);
                h.flags |= AgesMoveH.AGES_MOVE_HIT_START_PENETRATING;
                h.location = V(start);
                h.normal = V(p.normal);
                h.impact_point = V(p.point);
                h.impact_normal = V(p.impactNormal);
                h.penetration_depth = p.depth;
                hits[count++] = h;
            }

            if (best >= 0)
            {
                var hit = casts[best];
                var fix = fixes[best];
                ulong id = EntityId.ToULong(hit.colliderEntityId);
                var h = Blocking(id);
                float t = math.saturate(hit.distance / length);
                float3 normal = (fix.flags & 1) != 0 ? fix.normal : (float3)hit.normal;
                float3 point = hit.point;
                float3 impact = normal;
                if (Colliders.TryGetValue(id, out var info) && info.shape == ColliderShape.Box)
                    impact = info.FaceNormal(point, dir, normal);
                else if ((fix.flags & 2) != 0)
                    impact = fix.impactNormal;
                h.time = t;
                h.distance = hit.distance;
                h.location = V(start + dir * (length * t));
                h.impact_point = V(point);
                h.normal = V(normal);
                h.impact_normal = V(impact);
                hits[count++] = h;
            }
            result.hit_count = (uint)count;
        }

        static bool Penetrates(ulong id, int overlap, NativeArray<ColliderHit> overlaps, NativeArray<Penetration> penetrations)
        {
            for (int k = 0; k < OverlapHits; k++)
            {
                int at = overlap * OverlapHits + k;
                ulong other = EntityId.ToULong(overlaps[at].entityId);
                if (other == 0) return false;
                if (other == id) return penetrations[at].valid != 0;
            }
            return false;
        }

        bool Ignored(ulong id, ulong character) =>
            Colliders.TryGetValue(id, out var info) && info.motor != 0 && (CharacterCollision != 0 || info.motor == character);

        AgesMoveHit Blocking(ulong id)
        {
            var h = new AgesMoveHit { flags = AgesMoveH.AGES_MOVE_HIT_BLOCKING };
            if (!Colliders.TryGetValue(id, out var info)) return h;
            h.flags |= info.flags;
            h.walkable_slope_cos = info.slopeCos;
            h.surface = info.surface;
            if (info.body != 0)
            {
                h.flags |= AgesMoveH.AGES_MOVE_HIT_DYNAMIC_BODY;
                h.body = info.body;
            }
            return h;
        }

        static AgesVec3 V(float3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct ResolveJob : IJobParallelFor
    {
        public AgesMoveWorld World;
        public int Count, BatchSize;
        [ReadOnly] public NativeArray<AgesMoveQuery> Queries;
        [ReadOnly] public NativeArray<AgesMoveQueryResult> Results;
        [NativeDisableParallelForRestriction] public NativeArray<int> Error;

        public void Execute(int batch)
        {
            ref var slot = ref MoveShared.Slot.Data;
            int begin = batch * BatchSize;
            int end = math.min(Count, begin + BatchSize);
            var queries = new AgesCview { data = Queries.GetUnsafeReadOnlyPtr(), count = (ulong)Count, stride = (uint)sizeof(AgesMoveQuery) };
            var results = new AgesCview { data = Results.GetUnsafeReadOnlyPtr(), count = (ulong)Count, stride = (uint)sizeof(AgesMoveQueryResult) };
            var packet = new AgesMoveResolvePacket { world = World, queries = &queries, results = &results };
            int r = slot.api.resolve_range(slot.ctx, &packet, (uint)begin, (uint)end);
            if (r < 0) Error[0] = r;
        }
    }

    [BurstCompile(CompileSynchronously = true)]
    unsafe struct PresentJob : IJobParallelFor
    {
        public AgesMoveWorld World;
        public float Alpha, FrameSeconds;
        public int Count, BatchSize;
        [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> Transforms;

        public void Execute(int batch)
        {
            ref var slot = ref MoveShared.Slot.Data;
            int begin = batch * BatchSize;
            int end = math.min(Count, begin + BatchSize);
            var view = new AgesView { data = Transforms.GetUnsafePtr(), count = (ulong)Count, stride = (uint)sizeof(AgesTransform) };
            var packet = new AgesMovePresentPacket { world = World, alpha = Alpha, frame_seconds = FrameSeconds, transforms = &view };
            slot.api.present_range(slot.ctx, &packet, (uint)begin, (uint)end);
        }
    }
}
