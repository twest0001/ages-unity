// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>
    /// One native navigation world: its tiles, links and agents. Each frame the agents'
    /// transforms go in, a Burst job runs paths, following and avoidance, and desired
    /// velocities and events come out. The library decides; the components move.
    /// </summary>
    [ExecuteAlways]
    [DefaultExecutionOrder(-50)]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Navigation/Nav World")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavWorld.png")]
    public sealed unsafe partial class NavWorld : MonoBehaviour
    {
        [Tooltip("Agent type this world is built and queried for.")]
        public NavAgentType agentType;
        [Tooltip("Slot 0 is the default filter of queries and agents.")]
        public NavQueryFilter[] filters = new NavQueryFilter[0];
        [Tooltip("Avoidance profiles that agents choose from by slot number.")]
        public NavAvoidanceProfile[] avoidanceProfiles = new NavAvoidanceProfile[0];
        [Tooltip("A cooked bake to load when the world is created.")]
        public NavData data;

        [Header("Capacity")]
        [Tooltip("Most agents the world can simulate at once.")]
        [Min(1)] public int maxAgents = 1024;
        [Tooltip("Most navmesh tiles the world can hold.")]
        [Min(1)] public int maxTiles = 1024;
        [Tooltip("Most polygons one tile can hold.")]
        [Min(1)] public int maxPolygonsPerTile = 2048;
        [Tooltip("Most off-mesh links the world can hold.")]
        [Min(0)] public int maxLinks = 256;

        [Header("Update")]
        [Tooltip("Path requests answered per frame; the rest wait for the next frame.")]
        [Min(1)] public int pathRequestsPerFrame = 64;
        [Tooltip("Update the world every frame on its own; off means you call Tick from code.")]
        public bool autoUpdate = true;

        static readonly List<NavWorld> s_Live = new List<NavWorld>();
        public static IReadOnlyList<NavWorld> Live => s_Live;

        ulong _world;     // survives a script reload; the native world does too
        ulong _assetId;

        readonly Dictionary<ulong, NavAgent> _agents = new Dictionary<ulong, NavAgent>();
        NativeArray<AgesNavAgentState> _states;
        NativeArray<AgesNavAgentOutput> _outputs;
        NativeArray<AgesNavEvent> _events;
        NativeArray<int> _jobError;

        public static SystemHandle<AgesNavApi> System => NavSystem.Handle;
        public AgesNavWorld Handle => new AgesNavWorld { id = _world };
        public bool IsCreated => _world != 0;
        public int AgentCount => _agents.Count;

        /// <summary>The live world a component belongs to: a parent's, else the first one.</summary>
        public static NavWorld For(Component c)
        {
            var world = c.GetComponentInParent<NavWorld>();
            return world != null ? world : s_Live.Count > 0 ? s_Live[0] : null;
        }

        void OnEnable()
        {
            if (!s_Live.Contains(this)) s_Live.Add(this);
            if (IsCreated) Attach();
            else if (Application.isPlaying && agentType != null) Create();
        }

        void OnDisable()
        {
            s_Live.Remove(this);
            ReleaseScratch();
        }

        void OnDestroy() => Shutdown();

        void Update()
        {
            if (Application.isPlaying && autoUpdate) Tick(Time.deltaTime);
        }

        public void Create()
        {
            if (IsCreated) return;
            if (agentType == null) throw new InvalidOperationException($"{name}: the NavWorld needs an agent type");
            NavSystem.Open();
            System.Complete();
            var desc = new AgesNavWorldDesc
            {
                size = (uint)sizeof(AgesNavWorldDesc),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                settings = agentType.ToSettings(),
                origin = transform.position.ToAges(),
                max_tiles = (uint)maxTiles,
                max_polys_per_tile = (uint)maxPolygonsPerTile,
                max_agents = (uint)maxAgents,
                max_links = (uint)maxLinks,
            };
            AgesNavWorld world;
            Check(System.Api.world_create(System.Context, &desc, &world), "world_create");
            _world = world.id;
            ApplyProfiles();
            if (data != null && data.IsCooked) Load(data);
            if (!s_Live.Contains(this)) s_Live.Add(this);
        }

        void Attach()
        {
            NavSystem.Open();
            var info = NewInfo();
            if (System.Api.world_get_info(System.Context, Handle, &info) < 0)
            {
                _world = 0;
                return;
            }
            if (_assetId != 0 && data != null) NavSystem.Keep(_assetId, data.cooked);
        }

        public void Shutdown()
        {
            s_Live.Remove(this);
            if (IsCreated && System.IsAttached)
            {
                System.Complete();
                System.Api.world_destroy(System.Context, Handle);
                if (_assetId != 0) NavSystem.ReleaseAsset(_assetId);
                AgesHost.DrainLog();
            }
            _world = 0;
            _assetId = 0;
            _agents.Clear();
            ReleaseScratch();
        }

        void ReleaseScratch()
        {
            if (_states.IsCreated) _states.Dispose();
            if (_outputs.IsCreated) _outputs.Dispose();
            if (_events.IsCreated) _events.Dispose();
            if (_jobError.IsCreated) _jobError.Dispose();
        }

        /// <summary>Pushes the filter and avoidance assets to their slots.</summary>
        public void ApplyProfiles()
        {
            if (!IsCreated) return;
            System.Complete();
            for (int i = 0; i < filters.Length && i < (int)AgesNavH.AGES_NAV_MAX_FILTERS; i++)
            {
                if (filters[i] == null) continue;
                var f = filters[i].ToFilter();
                Check(System.Api.world_set_filter(System.Context, Handle, (uint)i, &f), "world_set_filter");
            }
            for (int i = 0; i < avoidanceProfiles.Length && i < (int)AgesNavH.AGES_NAV_MAX_AVOID_PROFILES; i++)
            {
                if (avoidanceProfiles[i] == null) continue;
                var p = avoidanceProfiles[i].ToParams();
                Check(System.Api.world_set_avoid_profile(System.Context, Handle, (uint)i, &p), "world_set_avoid_profile");
            }
        }

        /// <summary>Adds every tile of a cooked bake.</summary>
        public void Load(NavData cooked)
        {
            if (cooked == null || !cooked.IsCooked) throw new ArgumentException("NavData is not cooked");
            System.Complete();
            ulong id = cooked.AssetId;
            NavSystem.AddAsset(id, cooked.cooked);
            var all = new AgesCview { stride = (uint)sizeof(AgesNavTileCoord) };
            Check(System.Api.world_add_asset_tiles(System.Context, Handle, id, all), "world_add_asset_tiles");
            _assetId = id;
        }

        static AgesNavWorldInfo NewInfo() => new AgesNavWorldInfo
        {
            size = (uint)sizeof(AgesNavWorldInfo),
            version = AgesNavH.AGES_NAV_STRUCT_VERSION,
        };

        public AgesNavWorldInfo Info
        {
            get
            {
                var info = NewInfo();
                if (IsCreated) Check(System.Api.world_get_info(System.Context, Handle, &info), "world_get_info");
                return info;
            }
        }

        // ---- agents ----------------------------------------------------------------

        internal AgesNavAgent Add(NavAgent agent, AgesNavAgentParams parameters)
        {
            System.Complete();
            var position = agent.Position.ToAges();
            AgesNavAgent handle;
            Check(System.Api.agent_add(System.Context, Handle, &parameters, &position, &handle), "agent_add");
            _agents[handle.id] = agent;
            return handle;
        }

        internal void Adopt(NavAgent agent, AgesNavAgent handle) => _agents[handle.id] = agent;

        internal void Remove(AgesNavAgent handle)
        {
            _agents.Remove(handle.id);
            if (!IsCreated || !System.IsAttached) return;
            System.Complete();
            System.Api.agent_remove(System.Context, Handle, handle);
        }

        // ---- the frame -------------------------------------------------------------

        /// <summary>One navigation frame. Called from Update when autoUpdate is on.</summary>
        public void Tick(float deltaTime)
        {
            if (!IsCreated || deltaTime <= 0f) return;
            System.Complete();

            int count = 0;
            AgesCore.Reserve(ref _states, _agents.Count);
            foreach (var pair in _agents)
                _states[count++] = new AgesNavAgentState
                {
                    agent = new AgesNavAgent { id = pair.Key },
                    position = pair.Value.Position.ToAges(),
                    velocity = pair.Value.Velocity.ToAges(),
                    flags = pair.Value.ConsumeTeleport() ? AgesNavH.AGES_NAV_STATE_TELEPORTED : 0u,
                };
            var states = new AgesCview
            {
                data = _states.GetUnsafeReadOnlyPtr(), count = (ulong)count, stride = (uint)sizeof(AgesNavAgentState),
            };
            var frame = new AgesNavFrame
            {
                size = (uint)sizeof(AgesNavFrame),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                dt = deltaTime,
                max_path_requests = (uint)pathRequestsPerFrame,
            };
            uint jobs;
            Check(System.Api.update_begin(System.Context, Handle, &frame, states, &jobs), "update_begin");

            if (!_jobError.IsCreated) _jobError = new NativeArray<int>(1, Allocator.Persistent);
            _jobError[0] = 0;
            if (jobs > 0)
            {
                var handle = new UpdateJob { World = Handle, Error = _jobError }.Schedule((int)jobs, 8);
                System.AddDependency(handle);
                System.Complete();
            }

            var info = Info;
            AgesCore.Reserve(ref _outputs, (int)info.agent_count);
            AgesCore.Reserve(ref _events, (int)info.max_events);
            var result = new AgesNavFrameResult
            {
                size = (uint)sizeof(AgesNavFrameResult),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
            };
            Check(System.Api.update_end(System.Context, Handle, AgesCore.View(_outputs), AgesCore.View(_events), &result),
                "update_end");
            Check(_jobError[0], "update_range");

            for (int i = 0; i < result.outputs_written; i++)
                if (_agents.TryGetValue(_outputs[i].agent.id, out var agent)) agent.Apply(_outputs[i], deltaTime);
            // Copy first: a handler may add or remove agents, or tick again.
            var events = new AgesNavEvent[result.events_written];
            for (int i = 0; i < events.Length; i++) events[i] = _events[i];
            foreach (var e in events)
                if (_agents.TryGetValue(e.agent.id, out var agent)) agent.Raise(e);
        }

        [BurstCompile(CompileSynchronously = true)]
        struct UpdateJob : IJobParallelFor
        {
            public AgesNavWorld World;
            [NativeDisableParallelForRestriction] public NativeArray<int> Error;
            [Unity.Collections.LowLevel.Unsafe.NativeSetThreadIndex] int _thread;

            public void Execute(int index)
            {
                ref var slot = ref NavShared.Slot.Data;
                int r = slot.api.update_range(slot.ctx, World, (uint)index, (uint)index + 1, (uint)_thread);
                if (r < 0) Error[0] = r;
            }
        }

        // ---- queries ---------------------------------------------------------------

        /// <summary>A path from start to end. False if none; `partial` if it stops short.</summary>
        public bool TryFindPath(Vector3 start, Vector3 end, List<Vector3> path, out bool partial, int filterSlot = 0)
        {
            path.Clear();
            partial = false;
            if (!IsCreated) return false;
            System.Complete();
            var query = new AgesNavPathQuery
            {
                start = start.ToAges(), end = end.ToAges(), filter_slot = (uint)filterSlot,
                flags = AgesNavH.AGES_NAV_PATH_ALLOW_PARTIAL,
            };
            AgesNavPathResult result;
            var points = stackalloc AgesNavPathPoint[(int)AgesNavH.AGES_NAV_MAX_PATH_POINTS];
            var batch = new AgesNavPathBatch
            {
                size = (uint)sizeof(AgesNavPathBatch),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                queries = new AgesCview { data = &query, count = 1, stride = (uint)sizeof(AgesNavPathQuery) },
                results = new AgesView { data = &result, count = 1, stride = (uint)sizeof(AgesNavPathResult) },
                points = new AgesView
                {
                    data = points, count = AgesNavH.AGES_NAV_MAX_PATH_POINTS, stride = (uint)sizeof(AgesNavPathPoint),
                },
            };
            if (!QueryOk(System.Api.query_paths(System.Context, Handle, &batch, 0, 1, 0u), "query_paths")) return false;
            if (result.status == AgesNavH.AGES_NAV_QUERY_FAILED) return false;
            partial = result.status == AgesNavH.AGES_NAV_QUERY_PARTIAL;
            for (int i = 0; i < result.point_count; i++) path.Add(points[result.first_point + i].position.ToUnity());
            return true;
        }

        /// <summary>The nearest point on the navmesh within +/- extents.</summary>
        public bool TrySamplePosition(Vector3 position, Vector3 extents, out Vector3 nearest, int filterSlot = 0)
        {
            nearest = position;
            if (!IsCreated) return false;
            System.Complete();
            var query = new AgesNavPointQuery
            {
                position = position.ToAges(), extents = extents.ToAges(), filter_slot = (uint)filterSlot,
            };
            AgesNavPointResult result;
            var batch = NewBatch(&query, sizeof(AgesNavPointQuery), &result, sizeof(AgesNavPointResult));
            if (!QueryOk(System.Api.query_points(System.Context, Handle, &batch, 0, 1, 0u), "query_points")) return false;
            if (result.status == AgesNavH.AGES_NAV_QUERY_FAILED) return false;
            nearest = result.position.ToUnity();
            return true;
        }

        /// <summary>Walks the navmesh from start toward end. True if a boundary stops it.</summary>
        public bool Raycast(Vector3 start, Vector3 end, out Vector3 hit, out Vector3 normal, int filterSlot = 0)
        {
            hit = end;
            normal = Vector3.zero;
            if (!IsCreated) return false;
            System.Complete();
            var query = new AgesNavRayQuery { start = start.ToAges(), end = end.ToAges(), filter_slot = (uint)filterSlot };
            AgesNavRayResult result;
            var batch = NewBatch(&query, sizeof(AgesNavRayQuery), &result, sizeof(AgesNavRayResult));
            if (!QueryOk(System.Api.query_rays(System.Context, Handle, &batch, 0, 1, 0u), "query_rays")) return false;
            if (result.status == AgesNavH.AGES_NAV_QUERY_FAILED || result.t >= 1f) return false;
            hit = result.position.ToUnity();
            normal = result.normal.ToUnity();
            return true;
        }

        static AgesNavBatch NewBatch(void* query, int querySize, void* result, int resultSize) => new AgesNavBatch
        {
            size = (uint)sizeof(AgesNavBatch),
            version = AgesNavH.AGES_NAV_STRUCT_VERSION,
            queries = new AgesCview { data = query, count = 1, stride = (uint)querySize },
            results = new AgesView { data = result, count = 1, stride = (uint)resultSize },
        };

        static readonly System.Collections.Generic.HashSet<string> s_Reported = new System.Collections.Generic.HashSet<string>();

        /// <summary>
        /// Result of a query call. A failed query answers "no" and logs one error per kind of query, so a world
        /// that is not ready (no agent type, nothing baked) cannot flood the Console every frame.
        /// </summary>
        static bool QueryOk(int result, string what)
        {
            AgesHost.DrainLog();
            if (result == AgesAbiH.AGES_OK) return true;
            if (s_Reported.Add(what))
                Debug.LogError($"[ages:nav] {what} failed (code {result}). Check that the Nav World has an agent type and that a Nav Surface is baked. Further failures are not logged.");
            return false;
        }

        internal static void Check(int result, string what)
        {
            AgesHost.DrainLog();
            AgesCore.Check(result, what);
        }
    }
}
