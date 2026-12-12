// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>
    /// Owns one native crowd world. The frame is scheduled as jobs in Update and
    /// finished in LateUpdate; every method that changes the world finishes the
    /// frame first. The world survives a script reload.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [DefaultExecutionOrder(-50)]
    [AddComponentMenu("AGES/Crowd/Crowd World")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdWorld.png")]
    public sealed unsafe class CrowdWorld : MonoBehaviour
    {
        const int BatchSize = 64;

        [Tooltip("Lane graph the agents walk on.")]
        public LaneGraphAsset graph;
        [Min(1)] public int capacity = 2048;
        [Tooltip("Random seed; the same seed gives the same crowd behavior.")]
        public ulong seed = 1;
        [Tooltip("Distances (m) where the Medium, Low and Off levels begin. Zero keeps the library's value.")]
        public Vector3 lodDistances;

        ulong _world; // not serialized: survives a script reload, never saved to the scene
        int _slotCount;
        bool _inFrame;
        JobHandle _frame;
        NativeArray<AgesTransform> _poses;
        NativeArray<AgesCrowdSlotInfo> _infos;
        NativeArray<int> _status;
        NativeArray<AgesCrowdEvent> _events;

        static readonly List<CrowdWorld> s_Live = new List<CrowdWorld>();
        public static IReadOnlyList<CrowdWorld> Live => s_Live;

        /// <summary>Raised on the main thread after a frame, once per library event.</summary>
        public event Action<AgesCrowdEvent> AgentEvent;
        /// <summary>Raised after a frame with fresh poses.</summary>
        public event Action<CrowdWorld> FrameFinished;

        public bool IsCreated => _world != 0;
        public AgesCrowdWorld Handle => new AgesCrowdWorld { id = _world };
        public int SlotCount => _slotCount;
        public NativeArray<AgesTransform> Poses => _poses;
        public NativeArray<AgesCrowdSlotInfo> Slots => _infos;
        static SystemHandle<AgesCrowdApi> System => CrowdSystem.Handle;

        public void Create()
        {
            CrowdSystem.Open();
            if (IsCreated) return;
            if (graph == null) throw new InvalidOperationException("assign a cooked lane graph first");
            graph.Register();
            var desc = new AgesCrowdWorldDesc
            {
                size = (uint)sizeof(AgesCrowdWorldDesc),
                version = AgesCrowdH.AGES_CROWD_WORLD_DESC_VERSION,
                graph_id = graph.Id,
                seed = seed,
                agent_capacity = (uint)capacity,
            };
            System.Complete();
            AgesCrowdWorld world;
            AgesCore.Check(System.Api.world_create(System.Context, &desc, &world), "world_create");
            _world = world.id;
            ApplyLod();
            if (!s_Live.Contains(this)) s_Live.Add(this);
        }

        public void ApplyLod()
        {
            if (!IsCreated) return;
            FinishFrame();
            var p = CrowdSystem.DefaultLodParams();
            for (int i = 0; i < 3; i++)
            {
                float d = lodDistances[i];
                if (d <= 0) continue;
                p.distance[i + 1] = d;
                p.visible_distance[i + 1] = d * 1.5f;
            }
            AgesCore.Check(System.Api.world_set_lod_params(System.Context, Handle, &p), "world_set_lod_params");
        }

        void OnEnable()
        {
            if (IsCreated && !s_Live.Contains(this)) s_Live.Add(this);
        }

        void Start()
        {
            if (Application.isPlaying && graph != null) Create();
        }

        void Update()
        {
            if (!IsCreated || !Application.isPlaying) return;
            BeginFrame(Time.deltaTime);
        }

        void LateUpdate() => FinishFrame();

        void OnDisable()
        {
            FinishFrame();
            DisposeArrays();
            s_Live.Remove(this);
        }

        void OnDestroy() => DestroyWorld();

        public void DestroyWorld()
        {
            s_Live.Remove(this);
            if (!IsCreated || !System.IsAttached) { _world = 0; return; }
            FinishFrame();
            System.Complete();
            System.Api.world_destroy(System.Context, Handle);
            _world = 0;
        }

        /// <summary>Starts a frame: obstacles, step_begin, LOD on this thread, then the job chain.</summary>
        public void BeginFrame(float dt)
        {
            if (!IsCreated || _inFrame) return;
            System.Complete(); // MAIN calls never run beside another world's jobs
            CrowdObstacle.Apply(this);
            var viewers = stackalloc AgesCrowdViewer[(int)AgesCrowdH.AGES_CROWD_MAX_VIEWERS];
            int viewerCount = CrowdViewer.Fill(viewers, (int)AgesCrowdH.AGES_CROWD_MAX_VIEWERS);
            uint slots;
            AgesCore.Check(System.Api.step_begin(System.Context, Handle, dt, viewers, (uint)viewerCount, &slots), "step_begin");
            System.BeginWork(); // a hot-swap waits for the frame to end
            _inFrame = true;
            _slotCount = (int)slots;

            AgesCore.Reserve(ref _poses, Mathf.Max(1, _slotCount));
            AgesCore.Reserve(ref _infos, Mathf.Max(1, _slotCount));
            if (!_status.IsCreated) _status = new NativeArray<int>(1, Allocator.Persistent);
            _status[0] = 0;

            Phase(CrowdPhase.Lod, default).Complete();
            AgesCore.Check(System.Api.lod_commit(System.Context, Handle), "lod_commit");
            var h = Phase(CrowdPhase.Follow, default);
            h = Phase(CrowdPhase.Steer, h);
            h = Phase(CrowdPhase.Move, h);
            _frame = new CrowdPoseJob
            {
                World = Handle, SlotCount = _slotCount, BatchSize = BatchSize,
                Transforms = _poses, Infos = _infos, Status = _status,
            }.Schedule(CrowdPhaseJob.Batches(_slotCount, BatchSize), 1, h);
            System.AddDependency(_frame);
            JobHandle.ScheduleBatchedJobs();
        }

        JobHandle Phase(CrowdPhase phase, JobHandle after)
        {
            var job = new CrowdPhaseJob { World = Handle, Phase = phase, SlotCount = _slotCount, BatchSize = BatchSize, Status = _status };
            var handle = job.Schedule(CrowdPhaseJob.Batches(_slotCount, BatchSize), 1, after);
            System.AddDependency(handle);
            return handle;
        }

        public void FinishFrame()
        {
            if (!_inFrame) return;
            _inFrame = false;
            try
            {
                _frame.Complete();
                if (_status[0] < 0) Debug.LogError($"[ages] crowd job failed: {AgesCore.ResultName(_status[0])}", this);
                AgesCore.Check(System.Api.step_end(System.Context, Handle), "step_end");
            }
            finally { System.EndWork(); }
            DrainEvents();
            FrameFinished?.Invoke(this);
        }

        void DrainEvents()
        {
            if (!_events.IsCreated) _events = new NativeArray<AgesCrowdEvent>(256, Allocator.Persistent);
            uint n;
            do
            {
                AgesCore.Check(System.Api.events_drain(System.Context, Handle, (AgesCrowdEvent*)_events.GetUnsafePtr(),
                    (uint)_events.Length, &n), "events_drain");
                for (int i = 0; i < n; i++) AgentEvent?.Invoke(_events[i]);
            } while (n == _events.Length);
        }

        void DisposeArrays()
        {
            if (_poses.IsCreated) _poses.Dispose();
            if (_infos.IsCreated) _infos.Dispose();
            if (_status.IsCreated) _status.Dispose();
            if (_events.IsCreated) _events.Dispose();
            _slotCount = 0;
        }

        // ---- agents ---------------------------------------------------------

        public AgesCrowdAgent[] CreateAgents(AgesCrowdAgentDesc[] descs)
        {
            var agents = new AgesCrowdAgent[descs.Length];
            if (descs.Length == 0) return agents;
            FinishFrame();
            System.Complete();
            fixed (AgesCrowdAgentDesc* d = descs)
            fixed (AgesCrowdAgent* a = agents)
                AgesCore.Check(System.Api.agents_create(System.Context, Handle, d, (uint)descs.Length, a), "agents_create");
            return agents;
        }

        public void DestroyAgents(AgesCrowdAgent[] agents)
        {
            if (!IsCreated || agents.Length == 0) return;
            FinishFrame();
            System.Complete();
            fixed (AgesCrowdAgent* a = agents)
                AgesCore.Check(System.Api.agents_destroy(System.Context, Handle, a, (uint)agents.Length), "agents_destroy");
        }

        public void SetGoal(AgesCrowdAgent agent, AgesCrowdGoal goal)
        {
            FinishFrame();
            System.Complete();
            AgesCore.Check(System.Api.agents_set_goal(System.Context, Handle, &agent, &goal, 1), "agents_set_goal");
        }

        public void Teleport(AgesCrowdAgent agent, Vector3 position)
        {
            FinishFrame();
            System.Complete();
            var p = CrowdSystem.Vec(position);
            AgesCore.Check(System.Api.agents_teleport(System.Context, Handle, &agent, &p, 1), "agents_teleport");
        }

        public bool TryGetState(AgesCrowdAgent agent, out AgesCrowdAgentState state)
        {
            AgesCrowdAgentState s;
            int r = System.Api.agents_get(System.Context, Handle, &agent, 1, &s);
            state = s;
            return r >= 0 && s.flags != 0;
        }

        public void SetObstacles(AgesCrowdObstacle* obstacles, int count)
        {
            FinishFrame();
            System.Complete();
            AgesCore.Check(System.Api.obstacles_set(System.Context, Handle, obstacles, (uint)count), "obstacles_set");
        }

        public void SetLanesOpen(uint[] lanes, bool open)
        {
            if (!IsCreated || lanes.Length == 0) return;
            FinishFrame();
            System.Complete();
            fixed (uint* l = lanes)
                AgesCore.Check(System.Api.lanes_set_open(System.Context, Handle, l, (uint)lanes.Length, open ? 1u : 0u), "lanes_set_open");
        }

        public AgesCrowdWorldStats Stats()
        {
            var s = new AgesCrowdWorldStats { size = (uint)sizeof(AgesCrowdWorldStats), version = AgesCrowdH.AGES_CROWD_WORLD_STATS_VERSION };
            AgesCore.Check(System.Api.world_stats(System.Context, Handle, &s), "world_stats");
            return s;
        }

        public bool TryGetDebug(AgesCrowdAgent agent, out AgesCrowdAgentDebug debug)
        {
            var d = new AgesCrowdAgentDebug { size = (uint)sizeof(AgesCrowdAgentDebug), version = AgesCrowdH.AGES_CROWD_AGENT_DEBUG_VERSION };
            int r = System.Api.agent_debug(System.Context, Handle, agent, &d);
            debug = d;
            return r >= 0;
        }
    }
}
