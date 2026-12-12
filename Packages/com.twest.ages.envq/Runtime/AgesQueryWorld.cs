// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using H = Ages.Envq.AgesEnvqH;

namespace Ages.Envq
{
    /// <summary>One step round over a range of query slots (query_step_range is job-safe).</summary>
    [BurstCompile]
    unsafe struct EnvqStepJob : IJobParallelFor
    {
        [NativeDisableUnsafePtrRestriction] public AgesEnvqStepPacket* Packet;
        [ReadOnly] public NativeArray<byte> Skip;
        [NativeDisableParallelForRestriction] public NativeArray<uint> Counts;
        public NativeArray<int> Status;

        public void Execute(int slot)
        {
            if (Skip[slot] != 0)
            {
                Counts[slot] = 0;
                Status[slot] = 0;
                return;
            }
            ref var shared = ref EnvqShared.Slot.Data;
            Status[slot] = shared.api.query_step_range(shared.ctx, Packet, (uint)slot, (uint)slot + 1);
        }
    }

    /// <summary>
    /// Owns one native query world: pushes entities, runs query frames and
    /// perception updates, and answers their requests with Unity physics and
    /// NavMesh. One per scene.
    /// </summary>
    [AddComponentMenu("AGES/Environment Queries/Query World")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/QueryWorld.png")]
    [DefaultExecutionOrder(100)]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesQueryWorld : MonoBehaviour
    {
        [Header("Queries")]
        [Tooltip("Size in meters of the spatial grid cells used to look up entities; larger cells hold more entities each.")]
        [Min(0.1f)] public float cellSize = 4f;
        [Tooltip("Host requests one query may make per round.")] [Min(1)] public int requestCapacity = 256;
        [Tooltip("Item evaluations one query may make per frame. 0 = unlimited.")] [Min(0)] public int itemBudget = 4096;
        [Tooltip("Request batches executed per frame.")] [Min(1)] public int maxRounds = 4;
        [Tooltip("NavMesh requests answered per frame; the rest are asked again next frame.")] [Min(1)] public int navRequestsPerFrame = 512;
        [Tooltip("Queries stepped per frame, taken in turn. 0 = all.")] [Min(0)] public int maxQueriesPerFrame;
        [Tooltip("Seed of the random-best picks.")] public long seed = 1;

        [Header("Perception")]
        [Tooltip("Team table that says which teams are friendly, neutral or hostile to each other.")]
        public AgesTeamTable teams;
        [Tooltip("What blocks sight.")] public LayerMask sightLayers = Physics.DefaultRaycastLayers;
        [Tooltip("Line-of-sight checks per update.")] [Min(1)] public int maxSightChecks = 32;
        [Tooltip("Seconds between stimulus aging passes.")] [Min(0)] public float agingRate = 0.3f;
        [Tooltip("Delays hearing by distance / speed, in m/s. 0 = no delay.")] [Min(0)] public float speedOfSound;

        [Tooltip("Step in Update. Off: call Step yourself.")] public bool stepAutomatically = true;

        static readonly List<AgesQueryWorld> s_Live = new List<AgesQueryWorld>();
        /// <summary>Components that own a world right now.</summary>
        public static IReadOnlyList<AgesQueryWorld> Live => s_Live;

        ulong _world;
        int _sightCapacity; // max_los_per_update as the world was created with
        public bool IsCreated => _world != 0;
        public AgesEnvqWorld Handle => new AgesEnvqWorld { id = _world };
        static SystemHandle<AgesEnvqApi> System => Envq.Handle;

        // Entity id -> the version last sent.
        readonly Dictionary<ulong, int> _entities = new Dictionary<ulong, int>();
        readonly HashSet<uint> _tags = new HashSet<uint>();
        readonly Dictionary<ulong, AgesQueryHandle> _queries = new Dictionary<ulong, AgesQueryHandle>();
        readonly Dictionary<ulong, AgesPerception> _listeners = new Dictionary<ulong, AgesPerception>();
        readonly List<AgesEnvqSenseEvent> _senseEvents = new List<AgesEnvqSenseEvent>();
        readonly RequestExecutor _executor = new RequestExecutor();

        NativeArray<AgesEnvqHostRequest> _requests;
        NativeArray<AgesEnvqHostResult> _results;
        NativeArray<uint> _counts;
        NativeArray<byte> _skip;
        NativeArray<int> _status;

        /// <summary>What the last Step did.</summary>
        public struct FrameStats
        {
            public int slots, rounds, requests, navRequests, sightChecks;
            public double milliseconds, navMilliseconds;
        }

        [System.NonSerialized] public FrameStats Stats;

        /// <summary>Queries in flight (and finished debug runs not yet released).</summary>
        public IEnumerable<AgesQueryHandle> Running => _queries.Values;

        const int RecentCapacity = 32;
        /// <summary>The last finished queries, newest first (debugger).</summary>
        public readonly List<AgesQueryHandle> Recent = new List<AgesQueryHandle>();

        // ---- lifetime --------------------------------------------------------

        public void Create()
        {
            Envq.Open();
            if (IsCreated) return;
            var desc = new AgesEnvqWorldDesc
            {
                size = (uint)sizeof(AgesEnvqWorldDesc),
                version = H.AGES_ENVQ_WORLD_DESC_VERSION,
                cell_size = cellSize,
                max_queries_per_frame = (uint)maxQueriesPerFrame,
                seed = unchecked((ulong)seed),
                perception_aging_rate = agingRate,
                speed_of_sound = speedOfSound,
                max_los_per_update = (uint)(_sightCapacity = Mathf.Max(1, maxSightChecks)),
                sight_channel = unchecked((uint)sightLayers.value),
            };
            System.Complete();
            AgesEnvqWorld world;
            AgesCore.Check(System.Api.world_create(System.Context, &desc, &world), "world_create");
            _world = world.id;
            s_Live.Add(this);
            ApplyTeams();
        }

        public void ApplyTeams()
        {
            if (!IsCreated || teams == null) return;
            var list = new AgesEnvqAttitude[teams.overrides.Count];
            for (int i = 0; i < list.Length; i++)
            {
                var o = teams.overrides[i];
                list[i] = new AgesEnvqAttitude { team_a = (uint)o.team, team_b = (uint)o.regards, attitude = (int)o.attitude };
            }
            System.Complete();
            fixed (AgesEnvqAttitude* p = list)
                AgesCore.Check(System.Api.attitudes_set(System.Context, Handle, p, (uint)list.Length), "attitudes_set");
        }

        public void DestroyWorld()
        {
            s_Live.Remove(this);
            if (IsCreated && System.IsAttached)
            {
                System.Complete();
                System.Api.world_destroy(System.Context, Handle);
            }
            _world = 0;
            ReleaseBuffers();
            _entities.Clear();
            _tags.Clear();
            Recent.Clear();
            foreach (var p in _listeners.Values)
            {
                p.Listener = default;
                p.World = null;
            }
            _listeners.Clear();
            var pending = new List<AgesQueryHandle>(_queries.Values);
            _queries.Clear();
            foreach (var q in pending)
            {
                q.World = null;
                if (q.IsDone) continue;
                q.Status = AgesQueryStatus.Aborted;
                q.Complete();
            }
        }

        void OnDisable() => DestroyWorld();

        // Here rather than in OnDisable: in Edit Mode the owner of the world calls
        // DestroyWorld and OnDisable never runs. They are recreated on demand.
        void ReleaseBuffers()
        {
            _executor.Dispose();
            if (_requests.IsCreated) _requests.Dispose();
            if (_results.IsCreated) _results.Dispose();
            if (_counts.IsCreated) _counts.Dispose();
            if (_skip.IsCreated) _skip.Dispose();
            if (_status.IsCreated) _status.Dispose();
        }

        void Update()
        {
            if (stepAutomatically && Application.isPlaying) Step(Time.deltaTime);
        }

        /// <summary>One frame: entities, perception, queries.</summary>
        public void Step(float dt)
        {
            var clock = global::System.Diagnostics.Stopwatch.StartNew();
            Create();
            Stats = default;
            _executor.NavMilliseconds = 0;
            SyncEntities();
            StepPerception(dt);
            StepQueries();
            Stats.navMilliseconds = _executor.NavMilliseconds;
            Stats.milliseconds = clock.Elapsed.TotalMilliseconds;
        }

        // ---- entities --------------------------------------------------------

        // The tags test treats a tag as also having its ancestors, so each dotted
        // name is defined with its whole chain.
        uint DefineTag(string name)
        {
            uint parent = 0, id = 0;
            var defs = new List<AgesEnvqTagDef>();
            for (int end = name.IndexOf('.'); ; end = name.IndexOf('.', end + 1))
            {
                id = AgesCore.TagId(end < 0 ? name : name.Substring(0, end));
                if (_tags.Add(id)) defs.Add(new AgesEnvqTagDef { id = id, parent_id = parent });
                parent = id;
                if (end < 0) break;
            }
            if (defs.Count > 0)
            {
                var array = defs.ToArray();
                fixed (AgesEnvqTagDef* p = array)
                    AgesCore.Check(System.Api.tags_define(System.Context, Handle, p, (uint)array.Length), "tags_define");
            }
            return id;
        }

        AgesEnvqEntityDesc Describe(AgesQueryEntity e)
        {
            var t = e.transform;
            var d = new AgesEnvqEntityDesc
            {
                id = e.Id,
                pos = Envq.Vec(t.position),
                team = (uint)e.team,
                rot = Envq.Quat(t.rotation),
                velocity = Envq.Vec(e.Velocity()),
                flags = (e.sightTarget ? H.AGES_ENVQ_ENTITY_SIGHT_TARGET : 0u) |
                        (e.CanBeSeenFrom != null ? H.AGES_ENVQ_ENTITY_HOST_VISIBILITY : 0u),
                // World axes: the library gets it only with the description, not with each motion.
                sight_offset = Envq.Vec(e.sightOffset),
                category = string.IsNullOrEmpty(e.category) ? 0u : DefineTag(e.category),
            };
            foreach (var tag in e.tags)
            {
                if (string.IsNullOrEmpty(tag)) continue;
                if (d.tags.count >= 7)
                {
                    Debug.LogWarning($"[ages] envq: {e.name} has more than 7 tags; the rest are ignored", e);
                    break;
                }
                d.tags.ids[d.tags.count++] = DefineTag(tag);
            }
            return d;
        }

        /// <summary>Adds new and changed entities, removes gone ones and moves the rest.</summary>
        public void SyncEntities()
        {
            Create();
            System.Complete();
            var upsert = new List<AgesEnvqEntityDesc>();
            var motion = new List<AgesEnvqEntityMotion>();
            var seen = new HashSet<ulong>();
            foreach (var e in AgesQueryEntity.All)
            {
                seen.Add(e.Id);
                if (!_entities.TryGetValue(e.Id, out var sent) || sent != e.Version)
                {
                    upsert.Add(Describe(e));
                    _entities[e.Id] = e.Version;
                }
                else
                {
                    var t = e.transform;
                    motion.Add(new AgesEnvqEntityMotion
                    {
                        id = e.Id,
                        pos = Envq.Vec(t.position),
                        rot = Envq.Quat(t.rotation),
                        velocity = Envq.Vec(e.Velocity()),
                    });
                }
            }
            var gone = new List<ulong>();
            foreach (var id in _entities.Keys)
                if (!seen.Contains(id)) gone.Add(id);
            foreach (var id in gone) _entities.Remove(id);

            if (gone.Count > 0)
            {
                var a = gone.ToArray();
                fixed (ulong* p = a) AgesCore.Check(System.Api.entities_remove(System.Context, Handle, p, (uint)a.Length), "entities_remove");
            }
            if (upsert.Count > 0)
            {
                var a = upsert.ToArray();
                fixed (AgesEnvqEntityDesc* p = a) AgesCore.Check(System.Api.entities_upsert(System.Context, Handle, p, (uint)a.Length), "entities_upsert");
            }
            if (motion.Count > 0)
            {
                var a = motion.ToArray();
                fixed (AgesEnvqEntityMotion* p = a) AgesCore.Check(System.Api.entities_set_motion(System.Context, Handle, p, (uint)a.Length), "entities_set_motion");
            }
        }

        // ---- queries ---------------------------------------------------------

        /// <summary>Starts a query. It runs over the next frames; the handle reports the end.</summary>
        public AgesQueryHandle Run(AgesQueryRequest request, Action<AgesQueryHandle> onFinished = null)
        {
            if (request == null || request.query == null) throw new ArgumentException("the request needs a query");
            SyncEntities();
            var cooked = Envq.Register(request.query);
            var handle = new AgesQueryHandle { World = this, Query = request.query, Debug = request.debug };
            if (onFinished != null) handle.Finished += onFinished;

            var prms = new List<AgesEnvqParam>();
            foreach (var kv in request.Params)
            {
                uint id = AgesCore.NameId(kv.Key);
                float value = cooked.angleParams.Contains(id) ? kv.Value * Mathf.Deg2Rad : kv.Value;
                prms.Add(new AgesEnvqParam { name = id, value = value });
            }
            foreach (var kv in cooked.parameters)
                if (!request.Params.ContainsKey(kv.Value)) handle.MissingParams.Add(kv.Value);

            var values = new List<AgesEnvqContextValue>();
            var provided = new List<AgesContextValue>();
            foreach (var kv in cooked.contexts)
            {
                provided.Clear();
                if (request.Contexts.TryGetValue(kv.Value, out var supplied)) provided.AddRange(supplied);
                else kv.Value.Provide(request.querier, provided);
                foreach (var v in provided)
                    values.Add(new AgesEnvqContextValue
                    {
                        context = kv.Key,
                        flags = (v.hasRotation ? H.AGES_ENVQ_CTXV_HAS_ROTATION : 0u) | (v.entity != 0 ? H.AGES_ENVQ_CTXV_HAS_ENTITY : 0u),
                        entity = v.entity,
                        pos = Envq.Vec(v.position),
                        rot = Envq.Quat(v.hasRotation ? v.rotation : Quaternion.identity),
                    });
            }

            var querier = request.querier != null ? request.querier.GetComponent<AgesQueryEntity>() : null;
            var at = request.querier != null ? request.querier.transform : transform;
            var listener = request.querier != null ? request.querier.GetComponent<AgesPerception>() : null;
            var paramArray = prms.ToArray();
            var valueArray = values.ToArray();
            AgesEnvqQuery query;
            System.Complete();
            fixed (AgesEnvqParam* p = paramArray)
            fixed (AgesEnvqContextValue* c = valueArray)
            {
                var desc = new AgesEnvqRunDesc
                {
                    size = (uint)sizeof(AgesEnvqRunDesc),
                    version = H.AGES_ENVQ_RUN_DESC_VERSION,
                    template_id = request.query.TemplateId,
                    mode = (int)request.mode,
                    flags = request.debug ? H.AGES_ENVQ_RUN_DEBUG : 0u,
                    querier = querier != null && querier.isActiveAndEnabled ? querier.Id : 0,
                    querier_pos = Envq.Vec(at.position),
                    querier_team = querier != null ? (uint)querier.team : 255u,
                    querier_rot = Envq.Quat(at.rotation),
                    // A listener handle only means something in the world that made it.
                    listener = listener != null && listener.World == this ? listener.Listener : default,
                    seed = request.seed,
                    param_count = (uint)paramArray.Length,
                    context_count = (uint)valueArray.Length,
                    @params = p,
                    contexts = c,
                };
                AgesCore.Check(System.Api.query_run(System.Context, Handle, &desc, &query), "query_run");
            }
            handle.Id = query.id;
            _queries[query.id] = handle;
            return handle;
        }

        /// <summary>
        /// Runs a query to its end within this call (tools and tests). It also
        /// advances every other running query of this world.
        /// </summary>
        public AgesQueryHandle RunNow(AgesQueryRequest request, int maxFrames = 1000)
        {
            var handle = Run(request);
            for (int i = 0; i < maxFrames && !handle.IsDone; i++) StepQueries();
            return handle;
        }

        internal void Abort(AgesQueryHandle handle)
        {
            if (!IsCreated) return;
            System.Complete();
            System.Api.query_abort(System.Context, Handle, new AgesEnvqQuery { id = handle.Id });
        }

        internal void Release(AgesQueryHandle handle)
        {
            if (!IsCreated || handle.Id == 0) return;
            System.Complete();
            System.Api.query_release(System.Context, Handle, new AgesEnvqQuery { id = handle.Id });
            _queries.Remove(handle.Id);
            handle.Id = 0;
        }

        void Reserve(int slots)
        {
            AgesCore.Reserve(ref _requests, slots * requestCapacity);
            AgesCore.Reserve(ref _results, slots * requestCapacity);
            AgesCore.Reserve(ref _counts, slots);
            AgesCore.Reserve(ref _skip, slots);
            AgesCore.Reserve(ref _status, slots);
        }

        void StepQueries()
        {
            System.Complete();
            uint slots;
            AgesCore.Check(System.Api.query_frame_begin(System.Context, Handle, &slots), "query_frame_begin");
            Stats.slots = (int)slots;
            if (slots > 0) Rounds((int)slots);
            uint finished;
            AgesCore.Check(System.Api.query_frame_end(System.Context, Handle, &finished), "query_frame_end");
            DrainQueryEvents();
        }

        void Rounds(int slots)
        {
            Reserve(slots);
            for (int s = 0; s < slots; s++) _skip[s] = 0;
            int nav = 0;
            for (int round = 0; ; round++)
            {
                var packet = new AgesEnvqStepPacket
                {
                    size = (uint)sizeof(AgesEnvqStepPacket),
                    version = H.AGES_ENVQ_STEP_PACKET_VERSION,
                    world = Handle,
                    round = (uint)round,
                    request_capacity = (uint)requestCapacity,
                    item_budget = (uint)itemBudget,
                    requests = AgesCore.View(_requests),
                    request_counts = AgesCore.View(_counts),
                    results = AgesCore.ReadView(_results),
                };
                var job = new EnvqStepJob { Packet = &packet, Skip = _skip, Counts = _counts, Status = _status };
                var scheduled = job.Schedule(slots, 1);
                System.AddDependency(scheduled);
                System.Complete();
                for (int s = 0; s < slots; s++) AgesCore.Check(_status[s], "query_step_range");

                // The last round only consumes: a batch is executed only when a step can follow it.
                if (round >= maxRounds) break;
                int total = 0;
                for (int s = 0; s < slots; s++)
                {
                    int count = (int)_counts[s];
                    if (count == 0) continue;
                    int wants = 0;
                    for (int i = 0; i < count; i++)
                        if (RequestExecutor.IsNavigation(_requests[s * requestCapacity + i].kind)) wants++;
                    // Over the cap the slot waits for the next frame, where its block is
                    // rebuilt. The first slot always goes through, so that a block larger
                    // than the cap still gets answered.
                    if (wants > 0 && nav > 0 && nav + wants > navRequestsPerFrame)
                    {
                        _skip[s] = 1;
                        _counts[s] = 0;
                        continue;
                    }
                    nav += wants;
                    total += count;
                }
                if (total == 0) break;
                _executor.Execute(_requests, _counts, slots, requestCapacity, _results);
                Stats.rounds++;
                Stats.requests += total;
            }
            Stats.navRequests = nav;
        }

        void DrainQueryEvents()
        {
            const int capacity = 64;
            var events = stackalloc AgesEnvqQueryEvent[capacity];
            while (IsCreated) // a Finished handler may destroy the world
            {
                uint n;
                AgesCore.Check(System.Api.query_events_drain(System.Context, Handle, events, capacity, &n), "query_events_drain");
                for (int i = 0; i < n; i++)
                {
                    if (!_queries.TryGetValue(events[i].query.id, out var handle)) continue;
                    ReadResults(handle, events[i]);
                    Recent.Insert(0, handle);
                    if (Recent.Count > RecentCapacity) Recent.RemoveAt(Recent.Count - 1);
                    if (!handle.Debug) Release(handle);
                    handle.Complete();
                }
                if (n < capacity) return;
            }
        }

        void ReadResults(AgesQueryHandle handle, in AgesEnvqQueryEvent e)
        {
            handle.Status = (AgesQueryStatus)e.status;
            var info = new AgesEnvqQueryInfo { size = (uint)sizeof(AgesEnvqQueryInfo), version = H.AGES_ENVQ_QUERY_INFO_VERSION };
            if (System.Api.query_info(System.Context, Handle, e.query, &info) >= 0)
            {
                handle.OptionIndex = (int)info.option_index;
                handle.Frames = (int)info.frames;
                handle.HostRequests = (int)info.host_requests;
                handle.Truncated = (info.flags & H.AGES_ENVQ_QINFO_TRUNCATED) != 0;
                handle.ReadMissingParam = (info.flags & H.AGES_ENVQ_QINFO_MISSING_PARAM) != 0;
            }
            handle.Results.Clear();
            if (handle.Status != AgesQueryStatus.Success || e.item_count == 0) return;
            var items = new AgesEnvqResultItem[e.item_count];
            uint count;
            fixed (AgesEnvqResultItem* p = items)
                AgesCore.Check(System.Api.query_results(System.Context, Handle, e.query, p, (uint)items.Length, &count), "query_results");
            for (int i = 0; i < count; i++)
                handle.Results.Add(new AgesQueryItem
                {
                    position = Envq.Vec(items[i].pos),
                    rotation = Envq.Quat(items[i].rot),
                    score = items[i].score,
                    entityId = items[i].entity,
                    type = (EnvqItemType)items[i].item_type,
                });
        }

        /// <summary>One generated item of a debug run.</summary>
        public struct DebugItem
        {
            public Vector3 position;
            public float score;
            public bool valid;
            public int failedTest; // index into `tests`, -1 = passed
            public ulong entityId;
            public float[] raw, weighted; // per test, in `tests` order
        }

        /// <summary>
        /// The item table of a finished debug run: `tests` receives the template
        /// test indices in run order. False when the run kept no debug data.
        /// </summary>
        public bool GetDebugItems(AgesQueryHandle handle, List<int> tests, List<DebugItem> items)
        {
            tests.Clear();
            items.Clear();
            if (!IsCreated || handle == null || !handle.Debug || handle.Id == 0) return false;
            var query = new AgesEnvqQuery { id = handle.Id };
            System.Complete();
            var indices = stackalloc uint[(int)AgesEnvqDefsH.AGES_ENVQ_MAX_TESTS];
            uint testCount;
            if (System.Api.query_debug_tests(System.Context, Handle, query, indices, AgesEnvqDefsH.AGES_ENVQ_MAX_TESTS, &testCount) < 0)
                return false;
            for (int i = 0; i < testCount; i++) tests.Add((int)indices[i]);

            uint count;
            System.Api.query_debug_items(System.Context, Handle, query, null, 0, null, 0, &count);
            if (count == 0) return true;
            var raw = new AgesEnvqDebugItem[count];
            var values = new float[count * testCount * 2];
            fixed (AgesEnvqDebugItem* p = raw)
            fixed (float* v = values)
                if (System.Api.query_debug_items(System.Context, Handle, query, p, count, v, (ulong)values.Length, &count) < 0)
                    return false;
            for (int i = 0; i < count; i++)
            {
                var item = new DebugItem
                {
                    position = Envq.Vec(raw[i].pos),
                    score = raw[i].score,
                    valid = raw[i].valid != 0,
                    failedTest = raw[i].failed_test,
                    entityId = raw[i].entity,
                    raw = new float[testCount],
                    weighted = new float[testCount],
                };
                for (int t = 0; t < testCount; t++)
                {
                    item.raw[t] = values[(i * testCount + t) * 2];
                    item.weighted[t] = values[(i * testCount + t) * 2 + 1];
                }
                items.Add(item);
            }
            return true;
        }

        // ---- perception -------------------------------------------------------

        /// <summary>A private world that never runs perception (the query tester's).</summary>
        internal bool QueriesOnly;

        internal void Report(AgesEnvqSenseEvent e)
        {
            if (!QueriesOnly) _senseEvents.Add(e);
        }

        void SyncListeners()
        {
            foreach (var p in AgesPerception.All)
            {
                if (p.settings == null || p.Body == null) continue;
                if (p.World != null && p.World != this) continue;
                if (p.Listener.id != 0 && !p.Dirty) continue;
                var config = p.settings.Cook();
                if (p.Listener.id == 0)
                {
                    var desc = new AgesEnvqListenerDesc
                    {
                        size = (uint)sizeof(AgesEnvqListenerDesc),
                        version = H.AGES_ENVQ_LISTENER_DESC_VERSION,
                        body = p.Body.Id,
                        team = (uint)p.Body.team,
                        config = &config,
                        user = p.Body.Id,
                    };
                    AgesEnvqListener listener;
                    AgesCore.Check(System.Api.listener_create(System.Context, Handle, &desc, &listener), "listener_create");
                    p.Listener = listener;
                    p.World = this;
                    _listeners[listener.id] = p;
                }
                else
                    AgesCore.Check(System.Api.listener_configure(System.Context, Handle, p.Listener, (uint)p.Body.team, &config),
                        "listener_configure");
                p.Dirty = false;
            }
        }

        internal void DestroyListener(AgesPerception p)
        {
            if (IsCreated && p.Listener.id != 0 && System.IsAttached)
            {
                System.Complete();
                System.Api.listener_destroy(System.Context, Handle, p.Listener);
            }
            _listeners.Remove(p.Listener.id);
            p.Listener = default;
            p.World = null;
        }

        internal void Forget(AgesPerception p, ulong entity)
        {
            if (!IsCreated || p.Listener.id == 0) return;
            System.Complete();
            System.Api.listener_forget(System.Context, Handle, p.Listener, entity);
        }

        internal void Known(AgesPerception p, List<AgesPercept> into)
        {
            if (!IsCreated || p.Listener.id == 0) return;
            System.Complete();
            uint count;
            System.Api.listener_known(System.Context, Handle, p.Listener, null, 0, &count);
            if (count == 0) return;
            var rows = new AgesEnvqPerceptionEvent[count];
            fixed (AgesEnvqPerceptionEvent* r = rows)
                if (System.Api.listener_known(System.Context, Handle, p.Listener, r, (uint)rows.Length, &count) < 0) return;
            for (int i = 0; i < count; i++) into.Add(AgesPercept.From(rows[i]));
        }

        void StepPerception(float dt)
        {
            System.Complete();
            SyncListeners();

            var views = new AgesEnvqListenerView[_listeners.Count];
            int n = 0;
            foreach (var p in _listeners.Values)
                views[n++] = new AgesEnvqListenerView
                {
                    listener = p.Listener,
                    eye = Envq.Vec(p.EyePosition),
                    dir = Envq.Vec(p.EyeDirection),
                };
            if (n > 0)
                fixed (AgesEnvqListenerView* v = views)
                    AgesCore.Check(System.Api.listeners_set_view(System.Context, Handle, v, (uint)n), "listeners_set_view");

            if (_senseEvents.Count > 0)
            {
                var events = _senseEvents.ToArray();
                _senseEvents.Clear();
                fixed (AgesEnvqSenseEvent* e = events)
                {
                    int r = System.Api.sense_events_push(System.Context, Handle, e, (uint)events.Length);
                    if (r < 0) Debug.LogWarning($"[ages] envq sense_events_push: {AgesCore.ResultName(r)}");
                }
            }

            using (var requests = new NativeArray<AgesEnvqLosRequest>(_sightCapacity, Allocator.TempJob))
            using (var results = new NativeArray<AgesEnvqLosResult>(_sightCapacity, Allocator.TempJob))
            {
                uint count;
                AgesCore.Check(System.Api.perception_update_begin(System.Context, Handle, dt,
                    (AgesEnvqLosRequest*)requests.GetUnsafePtr(), (uint)requests.Length, &count), "perception_update_begin");
                if (count > 0) _executor.ExecuteSight(requests, (int)count, results);
                AgesCore.Check(System.Api.perception_update_end(System.Context, Handle,
                    (AgesEnvqLosResult*)results.GetUnsafeReadOnlyPtr(), count), "perception_update_end");
                Stats.sightChecks = (int)count;
            }
            DrainPerceptionEvents();
        }

        void DrainPerceptionEvents()
        {
            const int capacity = 64;
            var events = stackalloc AgesEnvqPerceptionEvent[capacity];
            while (IsCreated) // an event handler may destroy the world
            {
                uint n;
                AgesCore.Check(System.Api.perception_events_drain(System.Context, Handle, events, capacity, &n),
                    "perception_events_drain");
                for (int i = 0; i < n; i++)
                    if (_listeners.TryGetValue(events[i].listener.id, out var p)) p.Dispatch(events[i]);
                if (n < capacity) return;
            }
        }
    }
}
