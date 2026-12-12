// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Hsm;
using Ages.SmartObjects;
using Unity.Collections;
using UnityEngine;

namespace Ages.Samples
{
    /// <summary>
    /// Agents rest, look for a bench, claim a seat, walk to it, sit and leave. The
    /// state machine lives in ages_hsm and the benches in ages_sobj; this class is
    /// the host side: tasks, walking and claims. It is driven by Tick(), so it runs
    /// in Edit Mode, and it is deterministic for a given seed and time step.
    /// </summary>
    public sealed class VillageSim : IDisposable
    {
        [Serializable]
        public struct Settings
        {
            public int agents;
            public int benches;
            public float size;
            public uint seed;
            public static Settings Default => new Settings { agents = 1000, benches = 500, size = 120f, seed = 12345 };
        }

        public struct Agent
        {
            public Vector3 position;
            public AgesHsmInstance machine;
            public AgesSobjObject bench;
            public uint seat;
            public AgesSobjClaim claim;
            public Vector3 target;
            public uint random;
        }

        const int SeatsPerBench = 2;
        const int QueryCapacity = 8;
        const float QueryRadius = 25f;
        const float IdleParam = 0, SpeedParam = 1;

        public readonly Settings Config;
        public readonly Agent[] Agents;
        public SmartObjectWorld World { get; private set; }
        public HsmScheduler Machines { get; private set; }
        public StateMachineAsset Behaviour { get; private set; }
        public SmartObjectTemplate BenchTemplate { get; private set; }
        public readonly List<SmartObject> Benches = new List<SmartObject>();

        public long Claims { get; private set; }
        public long FailedClaims { get; private set; }
        public long Releases { get; private set; }
        public long Invalidated { get; private set; }
        public long SeatsTaken { get; private set; }
        public int Frame { get; private set; }

        readonly GameObject _root;
        readonly List<int> _searching = new List<int>();
        readonly List<int> _claiming = new List<int>();
        NativeArray<AgesSobjQuery> _queries;
        NativeArray<AgesSobjQueryResult> _results;
        NativeArray<uint> _counts;
        NativeArray<int> _queryStatus;
        NativeArray<AgesSobjClaimRequest> _requests;
        NativeArray<AgesSobjClaimResult> _claimResults;
        NativeArray<AgesSobjEvent> _events;
        // Answers for the find and claim tasks, produced once per frame in batches.
        readonly TaskStatus[] _findAnswer;
        readonly TaskStatus[] _claimAnswer;

        public bool QueriesRanAsBurst => _queryStatus.IsCreated && _queryStatus[1] == 1;

        public VillageSim(Settings settings)
        {
            Config = settings;
            Agents = new Agent[settings.agents];
            _findAnswer = new TaskStatus[settings.agents];
            _claimAnswer = new TaskStatus[settings.agents];

            _root = new GameObject("Village (generated)") { hideFlags = HideFlags.DontSave };
            World = _root.AddComponent<SmartObjectWorld>();
            World.cellSize = 8f;
            World.tagRegistry = CreateTags();
            World.Create();
            BenchTemplate = CreateBenchTemplate();
            Behaviour = CreateBehaviour();

            uint rng = settings.seed;
            for (int i = 0; i < settings.benches; i++)
            {
                var go = new GameObject("Bench") { hideFlags = HideFlags.DontSave };
                go.transform.SetParent(_root.transform, false);
                var position = RandomPoint(ref rng);
                go.transform.SetPositionAndRotation(position, Quaternion.Euler(0, Next(ref rng) % 360, 0));
                var bench = go.AddComponent<SmartObject>();
                bench.world = World;
                bench.template = BenchTemplate;
                bench.Register((ulong)i);
                Benches.Add(bench);
            }

            Machines = new HsmScheduler();
            Machines.RegisterTask("wait", new WaitTask(this));
            Machines.RegisterTask("find", new FindTask(this));
            Machines.RegisterTask("claim", new ClaimTask(this));
            Machines.RegisterTask("walk", new WalkTask(this));
            Machines.RegisterTask("sit", new SitTask(this));
            Machines.RegisterTask("release", new ReleaseTask(this));
            for (int i = 0; i < settings.agents; i++)
            {
                ref var a = ref Agents[i];
                a.position = RandomPoint(ref rng);
                a.random = Next(ref rng) | 1u;
                a.machine = Machines.Create(Behaviour, (ulong)i);
                Machines.SetFloat(a.machine, (int)IdleParam, 0.1f + (Next(ref rng) % 200) / 100f);
                Machines.SetFloat(a.machine, (int)SpeedParam, 6f + (Next(ref rng) % 400) / 100f);
            }
        }

        // ---- procedural content -------------------------------------------

        static uint Next(ref uint state)
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        }

        Vector3 RandomPoint(ref uint rng)
        {
            float x = (Next(ref rng) % 10000) / 10000f - 0.5f;
            float z = (Next(ref rng) % 10000) / 10000f - 0.5f;
            return new Vector3(x * Config.size, 0, z * Config.size);
        }

        static TagRegistry CreateTags()
        {
            var tags = ScriptableObject.CreateInstance<TagRegistry>();
            tags.hideFlags = HideFlags.DontSave;
            tags.tags.Add(new TagRegistry.Tag { name = "rest" });
            tags.tags.Add(new TagRegistry.Tag { name = "rest.bench", parent = "rest" });
            return tags;
        }

        static SmartObjectTemplate CreateBenchTemplate()
        {
            var t = ScriptableObject.CreateInstance<SmartObjectTemplate>();
            t.hideFlags = HideFlags.DontSave;
            t.name = "Bench";
            t.Id = AgesCore.NameId("village.bench"); // fixed: ids are part of the saved state
            for (int i = 0; i < SeatsPerBench; i++)
                t.slots.Add(new SmartObjectTemplate.Slot
                {
                    position = new Vector3(i == 0 ? -0.5f : 0.5f, 0, 0),
                    tags = new[] { "rest.bench" },
                });
            return t;
        }

        /// <summary>
        /// root
        ///   idle   wait            -> errand
        ///   errand                  (event bench_lost -> idle)
        ///     find    find         -> claim | idle
        ///     claim   claim        -> walk  | idle
        ///     walk    walk         -> sit   | idle
        ///     sit     sit          timeout -> leave
        ///     leave   release      -> idle
        /// </summary>
        public static StateMachineAsset CreateBehaviour()
        {
            var m = ScriptableObject.CreateInstance<StateMachineAsset>();
            m.hideFlags = HideFlags.DontSave;
            m.name = "Villager";
            m.Id = AgesCore.NameId("village.villager");
            m.parameters.Add(new StateMachineAsset.Parameter { name = "idleSeconds", value = 1f });
            m.parameters.Add(new StateMachineAsset.Parameter { name = "speed", value = 8f });

            StateMachineAsset.Transition On(TransitionTrigger trigger, string target) =>
                new StateMachineAsset.Transition { trigger = trigger, targetKind = TargetKind.State, target = target };
            void Add(string name, string parent, string task, string[] taskParameters, params StateMachineAsset.Transition[] transitions) =>
                m.states.Add(new StateMachineAsset.State
                {
                    name = name,
                    parent = parent,
                    tasks = task == null ? null : new[] { new StateMachineAsset.Task { kind = task, parameters = taskParameters } },
                    transitions = transitions,
                });

            Add("root", "", null, null);
            Add("idle", "root", "wait", new[] { "idleSeconds" }, On(TransitionTrigger.TasksSucceeded, "errand"));
            var lost = On(TransitionTrigger.Event, "idle");
            lost.eventName = "bench_lost";
            lost.priority = 10;
            Add("errand", "root", null, null, lost);
            Add("find", "errand", "find", null,
                On(TransitionTrigger.TasksSucceeded, "claim"), On(TransitionTrigger.TasksFailed, "idle"));
            Add("claim", "errand", "claim", null,
                On(TransitionTrigger.TasksSucceeded, "walk"), On(TransitionTrigger.TasksFailed, "idle"));
            Add("walk", "errand", "walk", new[] { "speed" },
                On(TransitionTrigger.TasksSucceeded, "sit"), On(TransitionTrigger.TasksFailed, "idle"));
            var done = On(TransitionTrigger.Timeout, "leave");
            done.seconds = 3f;
            Add("sit", "errand", "sit", null, done);
            Add("leave", "errand", "release", null, On(TransitionTrigger.TasksSucceeded, "idle"));
            return m;
        }

        // ---- frame ---------------------------------------------------------

        public void Tick(float deltaTime)
        {
            Frame++;
            World.FlushTransforms();
            AnswerFinds();
            AnswerClaims();
            Machines.Tick(deltaTime);
            DrainEvents();
        }

        void AnswerFinds()
        {
            int n = _searching.Count;
            if (n == 0) return;
            AgesCore.Reserve(ref _queries, n);
            AgesCore.Reserve(ref _results, n * QueryCapacity);
            AgesCore.Reserve(ref _counts, n);
            if (!_queryStatus.IsCreated) _queryStatus = new NativeArray<int>(2, Allocator.Persistent);
            var require = Sobj.Tags(new[] { AgesCore.TagId("rest") });
            for (int q = 0; q < n; q++)
                _queries[q] = new AgesSobjQuery
                {
                    center = Sobj.Vec(Agents[_searching[q]].position),
                    radius = QueryRadius,
                    state_mask = AgesSobjH.AGES_SOBJ_SLOT_FREE,
                    max_results = QueryCapacity,
                    require_all = require,
                };
            _queryStatus[0] = 0;
            World.ScheduleQueries(_queries, n, _results, _counts, QueryCapacity, _queryStatus);
            Sobj.Handle.Complete();
            AgesCore.Check(_queryStatus[0], "query_range");
            for (int q = 0; q < n; q++)
            {
                int index = _searching[q];
                ref var a = ref Agents[index];
                int count = (int)_counts[q];
                if (count == 0)
                {
                    _findAnswer[index] = TaskStatus.Failed;
                    continue;
                }
                // Spread agents over the nearest few seats so they do not all race for one.
                var pick = _results[q * QueryCapacity + (int)(Next(ref a.random) % (uint)Math.Min(count, 4))];
                a.bench = pick.@object;
                a.seat = pick.slot;
                _findAnswer[index] = TaskStatus.Succeeded;
            }
            _searching.Clear();
        }

        void AnswerClaims()
        {
            int n = _claiming.Count;
            if (n == 0) return;
            AgesCore.Reserve(ref _requests, n);
            AgesCore.Reserve(ref _claimResults, n);
            for (int i = 0; i < n; i++)
            {
                var a = Agents[_claiming[i]];
                _requests[i] = new AgesSobjClaimRequest { @object = a.bench, slot = a.seat, claimer = (ulong)_claiming[i] + 1 };
            }
            World.ClaimBatch(_requests, n, _claimResults);
            for (int i = 0; i < n; i++)
            {
                int index = _claiming[i];
                var r = _claimResults[i];
                if (r.result >= 0)
                {
                    Agents[index].claim = r.claim;
                    Claims++;
                    _claimAnswer[index] = TaskStatus.Succeeded;
                }
                else
                {
                    FailedClaims++;
                    _claimAnswer[index] = TaskStatus.Failed;
                }
            }
            _claiming.Clear();
        }

        void DrainEvents()
        {
            AgesCore.Reserve(ref _events, 1024);
            int n;
            do
            {
                n = World.DrainEvents(_events);
                for (int i = 0; i < n; i++)
                {
                    var e = _events[i];
                    if (e.kind == AgesSobjH.AGES_SOBJ_EVENT_RELEASED) Releases++;
                    else if (e.kind == AgesSobjH.AGES_SOBJ_EVENT_INVALIDATED && e.claimer > 0 && e.claimer <= (ulong)Agents.Length)
                    {
                        Invalidated++;
                        int index = (int)(e.claimer - 1);
                        Agents[index].claim = default;
                        Machines.PostEvent(Agents[index].machine, "bench_lost");
                    }
                }
            } while (n == _events.Length);
        }

        /// <summary>
        /// Frees managed and native-array state but leaves the libraries' worlds and
        /// instances alive, as a script reload does.
        /// </summary>
        public void ReleaseManaged()
        {
            Machines?.Dispose();
            Machines = null;
            DisposeArrays();
            World.ReleaseManaged();
        }

        void DisposeArrays()
        {
            if (_queries.IsCreated) _queries.Dispose();
            if (_results.IsCreated) _results.Dispose();
            if (_counts.IsCreated) _counts.Dispose();
            if (_queryStatus.IsCreated) _queryStatus.Dispose();
            if (_requests.IsCreated) _requests.Dispose();
            if (_claimResults.IsCreated) _claimResults.Dispose();
            if (_events.IsCreated) _events.Dispose();
        }

        public void Dispose()
        {
            foreach (var scheduled in new[] { Sobj.Handle as SystemHandle, HsmSystem.Handle })
                if (scheduled.IsAttached) scheduled.Complete();
            if (Machines != null)
                foreach (var a in Agents)
                    if (HsmSystem.Handle.IsAttached) Machines.Destroy(a.machine);
            Machines?.Dispose();
            Machines = null;
            if (World != null) World.DestroyWorld();
            DisposeArrays();
            if (_root != null)
            {
                foreach (var bench in Benches) bench.world = null; // the world is gone already
                World.ReleaseManaged();
                UnityEngine.Object.DestroyImmediate(_root);
            }
        }

        // ---- tasks ---------------------------------------------------------

        abstract class VillageTask : IStateTask
        {
            protected readonly VillageSim Sim;
            protected VillageTask(VillageSim sim) => Sim = sim;
            public virtual TaskStatus Enter(in TaskContext c) => TaskStatus.Running;
            public virtual TaskStatus Tick(in TaskContext c, float dt) => TaskStatus.Running;
            public virtual void Exit(in TaskContext c) { }
        }

        sealed class WaitTask : VillageTask
        {
            readonly float[] _left;
            public WaitTask(VillageSim sim) : base(sim) => _left = new float[sim.Agents.Length];

            public override TaskStatus Enter(in TaskContext c)
            {
                _left[c.User] = c.Float(0);
                return TaskStatus.Running;
            }

            public override TaskStatus Tick(in TaskContext c, float dt) =>
                (_left[c.User] -= dt) <= 0 ? TaskStatus.Succeeded : TaskStatus.Running;
        }

        // find and claim are answered in one batch each at the start of the next frame.
        sealed class FindTask : VillageTask
        {
            public FindTask(VillageSim sim) : base(sim) { }

            public override TaskStatus Enter(in TaskContext c)
            {
                Sim._findAnswer[c.User] = TaskStatus.Running;
                Sim._searching.Add((int)c.User);
                return TaskStatus.Running;
            }

            public override TaskStatus Tick(in TaskContext c, float dt) => Sim._findAnswer[c.User];
        }

        sealed class ClaimTask : VillageTask
        {
            public ClaimTask(VillageSim sim) : base(sim) { }

            public override TaskStatus Enter(in TaskContext c)
            {
                Sim._claimAnswer[c.User] = TaskStatus.Running;
                Sim._claiming.Add((int)c.User);
                return TaskStatus.Running;
            }

            public override TaskStatus Tick(in TaskContext c, float dt) => Sim._claimAnswer[c.User];
        }

        sealed class WalkTask : VillageTask
        {
            readonly float[] _speed;
            public WalkTask(VillageSim sim) : base(sim) => _speed = new float[sim.Agents.Length];

            public override TaskStatus Enter(in TaskContext c)
            {
                ref var a = ref Sim.Agents[c.User];
                _speed[c.User] = c.Float(0);
                if (!Sim.World.TryGetSlot(a.bench, a.seat, out var info)) return TaskStatus.Failed;
                a.target = Sobj.Vec(info.world.pos);
                return TaskStatus.Running;
            }

            public override TaskStatus Tick(in TaskContext c, float dt)
            {
                ref var a = ref Sim.Agents[c.User];
                a.position = Vector3.MoveTowards(a.position, a.target, _speed[c.User] * dt);
                return (a.position - a.target).sqrMagnitude < 0.0001f ? TaskStatus.Succeeded : TaskStatus.Running;
            }
        }

        sealed class SitTask : VillageTask
        {
            public SitTask(VillageSim sim) : base(sim) { }

            public override TaskStatus Enter(in TaskContext c)
            {
                if (!Sim.World.Use(Sim.Agents[c.User].claim)) return TaskStatus.Failed;
                Sim.SeatsTaken++;
                return TaskStatus.Running;
            }
        }

        sealed class ReleaseTask : VillageTask
        {
            public ReleaseTask(VillageSim sim) : base(sim) { }

            public override TaskStatus Enter(in TaskContext c)
            {
                ref var a = ref Sim.Agents[c.User];
                if (a.claim.id != 0) Sim.World.Release(a.claim);
                a.claim = default;
                return TaskStatus.Succeeded;
            }
        }
    }
}
