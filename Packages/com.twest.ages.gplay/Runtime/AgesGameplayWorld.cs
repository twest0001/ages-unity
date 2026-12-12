// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Gameplay
{
    /// <summary>
    /// One gplay world. Each frame it advances targeting requests, answers their
    /// jobs with PhysX queries and hands the queued commands to listeners.
    /// </summary>
    [AddComponentMenu("AGES/Gameplay/Gameplay World")]
    [UnityEngine.Icon("Packages/com.twest.ages.gplay/Editor/Icons/AgesGplayWorld.png")]
    public unsafe partial class AgesGameplayWorld : MonoBehaviour
    {
        [Tooltip("Rounds of step and answer per frame for requests marked immediate.")]
        public int immediateRounds = 32;
        public LayerMask[] collisionFilters = { ~0 };

        /// <summary>Work the library wants done, in the order it was produced.</summary>
        public event Action<AgesGplayCmd> Command;
        /// <summary>A request is complete: read it with Results, then Release it.</summary>
        public event Action<AgesGplayTargetRequest> TargetingComplete;
        /// <summary>Answers HOST_SELECT, HOST_FILTER and HOST_SCORE jobs.</summary>
        [Tooltip("Answers HOST_SELECT, HOST_FILTER and HOST_SCORE jobs.")]
        public IHostTargetTask HostTask;

        public AgesGplayWorld World { get; private set; }

        readonly List<AgesGplayTargetRequest> m_Requests = new List<AgesGplayTargetRequest>();
        readonly Dictionary<ulong, bool> m_Immediate = new Dictionary<ulong, bool>();
        readonly List<AgesGplayTargetHit> m_Hits = new List<AgesGplayTargetHit>();
        readonly Collider[] m_Overlaps = new Collider[256];
        readonly RaycastHit[] m_RayHits = new RaycastHit[256];

        void OnEnable()
        {
            var handle = GameplaySystem.Open();
            var desc = new AgesGplayWorldDesc { size = (uint)sizeof(AgesGplayWorldDesc), version = AgesGplayH.AGES_GPLAY_WORLD_DESC_VERSION };
            AgesGplayWorld world;
            AgesCore.Check(handle.Api.world_create(handle.Context, &desc, &world), "world_create");
            World = world;
        }

        void OnDisable()
        {
            var handle = GameplaySystem.Handle;
            if (World.id != 0 && handle.IsAttached) handle.Api.world_destroy(handle.Context, World);
            World = default;
            m_Requests.Clear();
            m_Immediate.Clear();
        }

        /// <summary>Starts a request from `source` with a registered preset.</summary>
        public AgesGplayTargetRequest StartTargeting(ulong presetId, AgesTargetable source, Quaternion aim, bool immediate = false)
        {
            var handle = GameplaySystem.Handle;
            var t = source.transform;
            var desc = new AgesGplayTargetDesc
            {
                size = (uint)sizeof(AgesGplayTargetDesc),
                version = AgesGplayH.AGES_GPLAY_TARGET_DESC_VERSION,
                preset_id = presetId,
                instigator = source.Id,
                source = source.Id,
                source_transform = new AgesTransform { rot = To(t.rotation), pos = To(t.position), scale = To(t.lossyScale) },
                aim = To(aim),
                source_location = To(t.position),
                flags = immediate ? AgesGplayH.AGES_GPLAY_TARGET_IMMEDIATE : 0u,
            };
            AgesGplayTargetRequest request;
            AgesCore.Check(handle.Api.target_start(handle.Context, World, &desc, &request), "target_start");
            m_Requests.Add(request);
            m_Immediate[request.id] = immediate;
            return request;
        }

        public void Release(AgesGplayTargetRequest request)
        {
            var handle = GameplaySystem.Handle;
            handle.Api.target_release(handle.Context, World, request);
            m_Requests.Remove(request);
            m_Immediate.Remove(request.id);
        }

        /// <summary>The current targets of a request, in order.</summary>
        public AgesGplayTargetHit[] Results(AgesGplayTargetRequest request)
        {
            var handle = GameplaySystem.Handle;
            uint count = 0;
            var hits = new AgesGplayTargetHit[AgesGplayH.AGES_GPLAY_MAX_TARGETS];
            fixed (AgesGplayTargetHit* p = hits)
                if (handle.Api.target_results(handle.Context, World, request, p, (uint)hits.Length, &count) < 0)
                    return new AgesGplayTargetHit[0];
            Array.Resize(ref hits, (int)count);
            return hits;
        }

        void Update()
        {
            if (World.id == 0) return;
            for (int round = 0; round < immediateRounds; round++)
            {
                Step();
                if (!AnyImmediatePending()) break;
            }
            Report();
            Drain();
        }

        bool AnyImmediatePending()
        {
            foreach (var request in m_Requests)
                if (m_Immediate[request.id] && Status(request) != AgesGplayH.AGES_GPLAY_STATUS_COMPLETE)
                    return true;
            return false;
        }

        uint Status(AgesGplayTargetRequest request)
        {
            var handle = GameplaySystem.Handle;
            var info = new AgesGplayTargetInfo { size = (uint)sizeof(AgesGplayTargetInfo), version = AgesGplayH.AGES_GPLAY_TARGET_INFO_VERSION };
            return handle.Api.target_info(handle.Context, World, request, &info) < 0
                ? AgesGplayH.AGES_GPLAY_STATUS_COMPLETE : info.status;
        }

        void Step()
        {
            var handle = GameplaySystem.Handle;
            uint count = 0;
            if (handle.Api.target_count(handle.Context, World, &count) < 0 || count == 0) return;
            var jobs = new NativeArray<AgesGplayTargetJob>((int)count, Allocator.Temp);
            var view = AgesCore.View(jobs);
            uint written = 0;
            AgesCore.Check(handle.Api.target_step_range(handle.Context, World, 0, count, &view, &written), "target_step_range");
            for (int i = 0; i < written; i++) Answer(jobs[i]);
            jobs.Dispose();
        }

        void Answer(AgesGplayTargetJob job)
        {
            var reply = new AgesGplayTargetReply { request = job.request, task_index = job.task_index };
            m_Hits.Clear();
            var values = new float[job.target_count];
            var keep = new byte[job.target_count];
            switch (job.kind)
            {
                case var k when k == AgesGplayH.AGES_GPLAY_JOB_OVERLAP: Overlap(job); break;
                case var k when k == AgesGplayH.AGES_GPLAY_JOB_RAYCAST || k == AgesGplayH.AGES_GPLAY_JOB_SWEEP: Cast(job); break;
                case var k when k == AgesGplayH.AGES_GPLAY_JOB_DISTANCE: Distances(job, values); break;
                default: HostTask?.Answer(job, Results(job.request), m_Hits, values, keep); break;
            }
            bool perTarget = job.kind == AgesGplayH.AGES_GPLAY_JOB_DISTANCE
                || job.kind == AgesGplayH.AGES_GPLAY_JOB_HOST_SCORE || job.kind == AgesGplayH.AGES_GPLAY_JOB_HOST_FILTER;
            var hits = m_Hits.ToArray();
            reply.count = perTarget ? job.target_count : (uint)hits.Length;
            var handle = GameplaySystem.Handle;
            fixed (AgesGplayTargetHit* h = hits)
            fixed (float* v = values)
            fixed (byte* b = keep)
            {
                reply.hits = h;
                reply.values = v;
                reply.keep = b;
                int r = handle.Api.target_resolve(handle.Context, World, &reply, 1);
                if (r < 0) Debug.LogWarning($"[ages] gplay target_resolve: {AgesCore.ResultName(r)}", this);
            }
        }

        LayerMask Filter(uint id) => id < collisionFilters.Length ? collisionFilters[id] : (LayerMask)~0;

        void Overlap(in AgesGplayTargetJob job)
        {
            if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_SOURCE)
            {
                Debug.LogWarning("[ages] gplay: the source-collider area shape is not supported yet", this);
                return;
            }
            Vector3 center = From(job.start);
            Quaternion rot = From(job.rot);
            int mask = Filter(job.filter_id);
            int n;
            if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_BOX)
                n = UnityEngine.Physics.OverlapBoxNonAlloc(center, From(job.half_extents), m_Overlaps, rot, mask);
            else if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_CAPSULE)
            {
                Vector3 axis = From(job.axis) * Mathf.Max(0f, job.half_height - job.radius);
                n = UnityEngine.Physics.OverlapCapsuleNonAlloc(center - axis, center + axis, job.radius, m_Overlaps, mask);
            }
            else
                n = UnityEngine.Physics.OverlapSphereNonAlloc(center, job.radius, m_Overlaps, mask);
            for (int i = 0; i < n; i++)
            {
                var target = m_Overlaps[i].GetComponentInParent<AgesTargetable>();
                if (target == null) continue;
                Vector3 at = target.transform.position;
                m_Hits.Add(Hit(target, at, Vector3.zero, Vector3.Distance(center, at)));
            }
        }

        void Cast(in AgesGplayTargetJob job)
        {
            Vector3 start = From(job.start);
            Vector3 delta = From(job.end) - start;
            float length = delta.magnitude;
            if (length <= 0f) return;
            Vector3 dir = delta / length;
            int mask = Filter(job.filter_id);
            int n;
            if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_SPHERE)
                n = UnityEngine.Physics.SphereCastNonAlloc(start, job.radius, dir, m_RayHits, length, mask);
            else if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_BOX)
                n = UnityEngine.Physics.BoxCastNonAlloc(start, From(job.half_extents), dir, m_RayHits, From(job.rot), length, mask);
            else if (job.geom == AgesGplayH.AGES_GPLAY_GEOM_CAPSULE)
            {
                Vector3 axis = From(job.axis) * Mathf.Max(0f, job.half_height - job.radius);
                n = UnityEngine.Physics.CapsuleCastNonAlloc(start - axis, start + axis, job.radius, dir, m_RayHits, length, mask);
            }
            else
                n = UnityEngine.Physics.RaycastNonAlloc(start, dir, m_RayHits, length, mask);
            Array.Sort(m_RayHits, 0, n, Comparer<RaycastHit>.Create((a, b) => a.distance.CompareTo(b.distance)));
            for (int i = 0; i < n; i++)
            {
                var target = m_RayHits[i].collider.GetComponentInParent<AgesTargetable>();
                if (target == null) continue;
                // A sweep reports no point for a collider it already touches at the start.
                Vector3 point = m_RayHits[i].distance > 0f ? m_RayHits[i].point : start;
                m_Hits.Add(Hit(target, point, m_RayHits[i].normal, m_RayHits[i].distance));
                if ((job.flags & AgesGplayH.AGES_GPLAY_JOB_MULTI) == 0) break;
            }
        }

        void Distances(in AgesGplayTargetJob job, float[] values)
        {
            var targets = Results(job.request);
            Vector3 start = From(job.start);
            for (int i = 0; i < values.Length && i < targets.Length; i++)
            {
                var target = AgesTargetable.Find(targets[i].entity);
                var collider = target != null ? target.GetComponentInChildren<Collider>() : null;
                Vector3 at = From(targets[i].entity_location);
                // ClosestPoint takes these shapes only; the others use their bounds.
                if (collider is BoxCollider || collider is SphereCollider || collider is CapsuleCollider
                    || (collider is MeshCollider mesh && mesh.convex))
                    at = collider.ClosestPoint(start);
                else if (collider != null)
                    at = collider.ClosestPointOnBounds(start);
                values[i] = Vector3.Distance(start, at);
            }
        }

        static AgesGplayTargetHit Hit(AgesTargetable target, Vector3 point, Vector3 normal, float distance) =>
            new AgesGplayTargetHit
            {
                entity = target.Id,
                point = To(point),
                normal = To(normal),
                distance = distance,
                entity_location = To(target.transform.position),
                tags = target.TagSet(),
            };

        void Report()
        {
            for (int i = m_Requests.Count - 1; i >= 0; i--)
            {
                if (i >= m_Requests.Count) continue; // a listener released more than one
                var request = m_Requests[i];
                if (Status(request) != AgesGplayH.AGES_GPLAY_STATUS_COMPLETE) continue;
                m_Requests.RemoveAt(i);
                TargetingComplete?.Invoke(request);
            }
        }

        void Drain()
        {
            var handle = GameplaySystem.Handle;
            const int Capacity = 32;
            var commands = stackalloc AgesGplayCmd[Capacity];
            uint count = Capacity;
            while (count == Capacity)
            {
                if (handle.Api.commands_drain(handle.Context, World, commands, Capacity, &count) < 0) return;
                for (int i = 0; i < count; i++) Command?.Invoke(commands[i]);
            }
        }

        static AgesVec3 To(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        static AgesQuat To(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        static Vector3 From(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        static Quaternion From(AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);
    }

    /// <summary>
    /// A project's own selection, filter or scoring step. SELECT adds hits to `add`;
    /// SCORE writes `values` and FILTER writes `keep`, both in the order of `targets`.
    /// </summary>
    public interface IHostTargetTask
    {
        void Answer(in AgesGplayTargetJob job, AgesGplayTargetHit[] targets, List<AgesGplayTargetHit> add, float[] values, byte[] keep);
    }
}
