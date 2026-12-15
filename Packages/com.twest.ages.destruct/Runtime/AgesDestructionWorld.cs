// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Physics;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Destruct
{
    /// <summary>
    /// The destruction world of a scene. After each physics step it feeds body states
    /// and contacts to the library, steps it, and applies the body operations that
    /// come back. Destructibles find it by themselves; a scene without one gets one.
    /// </summary>
    [AddComponentMenu("AGES/Destruction/AGES Destruction World")]
    [DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.destruct/Editor/Icons/AgesDestructWorld.png")]
    public sealed unsafe class AgesDestructionWorld : MonoBehaviour
    {
        [Tooltip("The AGES Physics world that moves the pieces. None: the default one.")] public AgesPhysicsWorld physicsWorld;
        [Tooltip("Step after each physics step. Off: call Simulate yourself.")] public bool autoSimulate = true;
        [Min(0), Tooltip("Most pieces released per step. 0: no limit.")] public int maxReleasesPerStep;
        [Min(0), Tooltip("Contacts weaker than this (N·s) add no strain.")] public float minImpulse;
        [Range(0, 1), Tooltip("How much of its speed a body keeps when what it hits breaks. Set before the world is built.")]
        public float breakingMomentumKeep;

        [Header("Debris budget")]
        [Min(0), Tooltip("Most broken-off pieces simulated at once; over it the oldest are removed (or frozen). 0: no limit.")]
        public int maxDebrisBodies;
        [Tooltip("Over the limit, freeze the oldest pieces in place (static) instead of removing them.")]
        public bool freezeOverCap;
        [Min(0), Tooltip("Seconds asleep before a broken-off piece turns static for good. 0: never.")]
        public float freezeAfterSleep;
        [Min(0), Tooltip("Broken-off pieces smaller than this (m³) are removed once asleep. 0: keep them.")]
        public float minDebrisVolume;
        [Min(0), Tooltip("Seconds removed pieces take to shrink away. 0: at once.")]
        public float cullDuration = 0.5f;
        [Tooltip("Pack frozen debris (Freeze After Sleep, Freeze Over Cap) into shared static physics bodies of up to 256 pieces, instead of one body each.")]
        public bool mergeFrozenDebris = true;

        [Header("Drawing")]
        [Tooltip("Draw destructibles that share a collection together: one draw per submesh for all of them.")]
        public bool instancedDrawing = true;

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly List<AgesDestructionWorld> s_Worlds = new List<AgesDestructionWorld>();
        public static IReadOnlyList<AgesDestructionWorld> Worlds => s_Worlds;

        AgesDestructWorld _world;
        IDestructPhysics _bridge;
        ulong _nextUser = 1;
        readonly Dictionary<ulong, AgesDestructible> _objects = new Dictionary<ulong, AgesDestructible>();
        readonly Dictionary<ulong, AgesDestructible> _byHandle = new Dictionary<ulong, AgesDestructible>();
        readonly List<AgesDestructible> _ended = new List<AgesDestructible>();
        readonly List<AgesDestructBodyState> _states = new List<AgesDestructBodyState>();
        readonly List<AgesDestructContact> _contacts = new List<AgesDestructContact>();
        readonly List<Action> _afterStep = new List<Action>();
        readonly AgesDestructOp[] _ops = new AgesDestructOp[64];
        AgesDestructBodyState[] _stateArray = Array.Empty<AgesDestructBodyState>();
        AgesDestructContact[] _contactArray = Array.Empty<AgesDestructContact>();

        static T[] Grow<T>(ref T[] array, List<T> list)
        {
            if (array.Length < list.Count) array = new T[Mathf.NextPowerOfTwo(list.Count)];
            list.CopyTo(array);
            return array;
        }
        readonly AgesDestructEvent[] _events = new AgesDestructEvent[64];

        public bool IsBuilt => _world.id != 0;
        /// <summary>Milliseconds the last Simulate took (feeding states and contacts, the step, applying its ops).</summary>
        public double LastStepMilliseconds { get; private set; }
        public AgesDestructWorld Handle => _world;
        public event Action<AgesDestructEvent> onEvent;

        static ref AgesDestructApi Api => ref DestructSystem.Api;
        static void* Ctx => DestructSystem.Context;

        void OnEnable()
        {
            if (!Application.isPlaying) return;
            DestructLoop.Install();
            Build();
        }

        void OnDisable() => Teardown();

        public static AgesDestructionWorld For(GameObject go)
        {
            foreach (var w in s_Worlds)
                if (w != null && w.gameObject.scene == go.scene) return w;
            if (s_Worlds.Count > 0) return s_Worlds[0];
            var existing = FindAnyObjectByType<AgesDestructionWorld>();
            var world = existing != null ? existing : new GameObject("AGES Destruction World").AddComponent<AgesDestructionWorld>();
            world.Build();
            return world;
        }

        public void Build()
        {
            if (IsBuilt) return;
            DestructSystem.Open();
            PhysSystem.Open();
            if (physicsWorld == null) physicsWorld = AgesPhysicsWorld.Default;
            if (physicsWorld == null) physicsWorld = FindAnyObjectByType<AgesPhysicsWorld>();
            if (physicsWorld == null) physicsWorld = new GameObject("AGES Physics World").AddComponent<AgesPhysicsWorld>();
            physicsWorld.Build();
            var desc = new AgesDestructWorldDesc
            {
                size = (uint)sizeof(AgesDestructWorldDesc),
                version = AgesDestructH.AGES_DESTRUCT_WORLD_DESC_VERSION,
                max_releases_per_step = (uint)maxReleasesPerStep,
                min_impulse = minImpulse,
                breaking_momentum_keep = breakingMomentumKeep,
            };
            AgesDestructWorld created;
            AgesCore.Check(Api.world_create(Ctx, &desc, &created), "world_create");
            _world = created;
            _bridge = new PhysBridge(physicsWorld) { mergeFrozen = mergeFrozenDebris };
            s_Worlds.Add(this);
            ApplyBudget();
        }

        /// <summary>Sends the Debris budget fields to the library; call after changing them at runtime.</summary>
        public void ApplyBudget()
        {
            if (!IsBuilt) return;
            if (maxDebrisBodies <= 0 && freezeAfterSleep <= 0 && minDebrisVolume <= 0)
            {
                AgesCore.Check(Api.world_set_budget(Ctx, _world, null), "world_set_budget");
                return;
            }
            var b = new AgesDestructBudgetDesc
            {
                size = (uint)sizeof(AgesDestructBudgetDesc),
                version = AgesDestructH.AGES_DESTRUCT_BUDGET_DESC_VERSION,
                max_dynamic_bodies = (uint)Mathf.Max(0, maxDebrisBodies),
                flags = freezeOverCap ? AgesDestructH.AGES_DESTRUCT_BUDGET_FREEZE_OVER_CAP : 0u,
                freeze_after_sleep = Mathf.Max(0, freezeAfterSleep),
                min_volume = Mathf.Max(0, minDebrisVolume),
                removal_duration = Mathf.Max(0, cullDuration),
            };
            AgesCore.Check(Api.world_set_budget(Ctx, _world, &b), "world_set_budget");
        }

        /// <summary>Objects, bodies, dynamic, sleeping and frozen bodies now.</summary>
        public AgesDestructWorldStats Stats()
        {
            var st = new AgesDestructWorldStats
            {
                size = (uint)sizeof(AgesDestructWorldStats),
                version = AgesDestructH.AGES_DESTRUCT_WORLD_STATS_VERSION,
            };
            if (IsBuilt) AgesCore.Check(Api.world_stats(Ctx, _world, &st), "world_stats");
            return st;
        }

        /// <summary>
        /// Releases exactly `nodes` of `d` (and their unreleased ancestors), as the
        /// server's break did: no strain, no propagation. `impulse` (N·s, world) is
        /// shared by the released bodies. The ops apply now; events arrive at once.
        /// </summary>
        public void Release(AgesDestructible d, ReadOnlySpan<uint> nodes, Vector3 impulse = default)
        {
            if (!IsBuilt || d.Handle.id == 0 || nodes.Length == 0) return;
            fixed (uint* p = nodes)
            {
                var desc = new AgesDestructReleaseDesc
                {
                    size = (uint)sizeof(AgesDestructReleaseDesc),
                    version = AgesDestructH.AGES_DESTRUCT_RELEASE_DESC_VERSION,
                    @object = d.Handle,
                    nodes = new AgesCview { data = p, count = (ulong)nodes.Length, stride = sizeof(uint) },
                    impulse = impulse.ToAges(),
                };
                AgesCore.Check(Api.object_release(Ctx, _world, &desc), "object_release");
            }
            Flush();
        }

        /// <summary>Node bitmask of `d` (AGES_DESTRUCT_BITS_*): node n is word n / 32, bit n % 32. Returns the word count.</summary>
        public int NodeBits(AgesDestructible d, int kind, uint[] words)
        {
            if (!IsBuilt || d.Handle.id == 0) return 0;
            uint count = 0;
            fixed (uint* p = words)
                AgesCore.Check(Api.object_node_bits(Ctx, _world, d.Handle, kind, p, (uint)(words?.Length ?? 0), &count), "object_node_bits");
            return (int)count;
        }

        /// <summary>
        /// Debris sync, host side: one pose per body of `d` (where it is, how it moves,
        /// whether it is static). Returns the count; `into` grows to fit.
        /// </summary>
        public int Poses(AgesDestructible d, ref AgesDestructPose[] into)
        {
            if (!IsBuilt || d.Handle.id == 0) return 0;
            uint count = 0;
            into ??= new AgesDestructPose[16];
            for (;;)
            {
                int r;
                fixed (AgesDestructPose* p = into)
                    r = Api.object_poses(Ctx, _world, d.Handle, p, (uint)into.Length, &count);
                if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                {
                    AgesCore.Check(r, "object_poses");
                    return (int)count;
                }
                into = new AgesDestructPose[System.Math.Max((int)count, into.Length * 2)];
            }
        }

        /// <summary>
        /// Debris sync, client side: moves each body of `d` named by a host pose (apply
        /// the host's released bits first; a pose whose body is not split off here yet
        /// is skipped). Returns the poses that found a body.
        /// </summary>
        public int ApplyPoses(AgesDestructible d, ReadOnlySpan<AgesDestructPose> poses)
        {
            if (!IsBuilt || d.Handle.id == 0 || poses.Length == 0) return 0;
            uint applied = 0;
            fixed (AgesDestructPose* p = poses)
                AgesCore.Check(Api.object_set_poses(Ctx, _world, d.Handle, p, (uint)poses.Length, &applied), "object_set_poses");
            Flush();
            return (int)applied;
        }

        // The contacts the last step fed the library (for checks).
        internal IReadOnlyList<AgesDestructContact> LastContacts => _contacts;
        internal PhysBridge Bridge => _bridge as PhysBridge;

        /// <summary>Frozen debris bodies packed into shared static bodies, and how many of those there are.</summary>
        public (int merged, int groups) MergeStats() =>
            _bridge is PhysBridge pb ? (pb.MergedBodies, pb.MergeGroups) : (0, 0);

        /// <summary>
        /// Cracks exactly `nodes` of `d` (they stay; EVENT_CRACKED with FORCED): how a
        /// client applies the server's crack bits. Already cracked nodes are skipped.
        /// </summary>
        public void Crack(AgesDestructible d, ReadOnlySpan<uint> nodes)
        {
            if (!IsBuilt || d.Handle.id == 0 || nodes.Length == 0) return;
            fixed (uint* p = nodes)
            {
                var desc = new AgesDestructReleaseDesc
                {
                    size = (uint)sizeof(AgesDestructReleaseDesc),
                    version = AgesDestructH.AGES_DESTRUCT_RELEASE_DESC_VERSION,
                    @object = d.Handle,
                    nodes = new AgesCview { data = p, count = (ulong)nodes.Length, stride = sizeof(uint) },
                    flags = AgesDestructH.AGES_DESTRUCT_RELEASE_CRACK,
                };
                AgesCore.Check(Api.object_release(Ctx, _world, &desc), "object_release");
            }
            Flush();
        }

        /// <summary>
        /// Accumulated damage of each node of `d` as a share of its threshold (0 none,
        /// 1 breaks; released and removed nodes read 1). Returns the node count.
        /// </summary>
        public int NodeDamage(AgesDestructible d, float[] into)
        {
            if (!IsBuilt || d.Handle.id == 0) return 0;
            uint count = 0;
            fixed (float* p = into)
            {
                int r = Api.object_node_damage(Ctx, _world, d.Handle, p, (uint)(into?.Length ?? 0), &count);
                if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "object_node_damage");
            }
            return (int)count;
        }

        public void Teardown()
        {
            if (!IsBuilt) return;
            foreach (var d in new List<AgesDestructible>(_objects.Values))
                if (d != null) Remove(d);
            _bridge.Clear();
            foreach (var g in _draw.Values) g.batch.Dispose();
            _draw.Clear();
            AgesCore.Check(Api.world_destroy(Ctx, _world), "world_destroy");
            _world = default;
            _objects.Clear();
            _byHandle.Clear();
            s_Worlds.Remove(this);
        }

        internal void Add(AgesDestructible d)
        {
            Build();
            d.collection.Register();
            ulong user = _nextUser++;
            var t = d.transform;
            var scale = t.lossyScale;
            if (scale.x < 0 || scale.y < 0 || scale.z < 0)
                Debug.LogWarning($"[ages:destruct] {d.name}: negative scale is not supported; its size is used.", d);
            scale = new Vector3(Mathf.Max(Mathf.Abs(scale.x), 1e-4f), Mathf.Max(Mathf.Abs(scale.y), 1e-4f), Mathf.Max(Mathf.Abs(scale.z), 1e-4f));
            var pose = DestructConvert.Pose(t.position, t.rotation);
            pose.scale = scale.ToAges();
            var desc = new AgesDestructObjectDesc
            {
                size = (uint)sizeof(AgesDestructObjectDesc),
                version = AgesDestructH.AGES_DESTRUCT_OBJECT_DESC_VERSION,
                asset_id = d.collection.AssetId,
                user = user,
                transform = pose,
                flags = d.Flags,
                damage_scale = d.damageScale,
            };
            AgesDestructObject created;
            AgesCore.Check(Api.object_create(Ctx, _world, &desc, &created), "object_create");
            _objects[user] = d;
            _byHandle[created.id] = d;
            d.Bind(this, created, user);
            Flush();
        }

        internal void Remove(AgesDestructible d)
        {
            if (!IsBuilt || d.Handle.id == 0) return;
            AgesCore.Check(Api.object_destroy(Ctx, _world, d.Handle), "object_destroy");
            Flush();
            _objects.Remove(d.User);
            _byHandle.Remove(d.Handle.id);
            d.Bind(null, default, 0);
        }

        /// <summary>Called once after each physics step.</summary>
        public void Simulate(float dt)
        {
            if (!IsBuilt || physicsWorld == null || !physicsWorld.IsBuilt) return;
            long started = System.Diagnostics.Stopwatch.GetTimestamp();
            _bridge.ReadStates(_states);
            if (_states.Count > 0)
            {
                var a = Grow(ref _stateArray, _states);
                fixed (AgesDestructBodyState* p = a) AgesCore.Check(Api.bodies_set_state(Ctx, _world, p, (uint)_states.Count), "bodies_set_state");
            }
            _bridge.ReadContacts(_contacts);
            if (_contacts.Count > 0)
            {
                var a = Grow(ref _contactArray, _contacts);
                fixed (AgesDestructContact* p = a) AgesCore.Check(Api.contacts_add(Ctx, _world, p, (uint)_contacts.Count), "contacts_add");
            }
            var step = new AgesDestructStepDesc
            {
                size = (uint)sizeof(AgesDestructStepDesc),
                version = AgesDestructH.AGES_DESTRUCT_STEP_DESC_VERSION,
                dt = dt,
            };
            AgesCore.Check(Api.step(Ctx, _world, &step), "step");
            Flush();
            // Handlers may add or remove destructibles: walk a copy.
            _ended.Clear();
            _ended.AddRange(_byHandle.Values);
            foreach (var d in _ended) d.EndStep();
            if (_afterStep.Count > 0)
            {
                foreach (var action in _afterStep) action();
                _afterStep.Clear();
                Flush();
            }
            if (_bridge is PhysBridge bridge)
            {
                bridge.mergeFrozen = mergeFrozenDebris;
                bridge.Commit();
            }
            if (breakingMomentumKeep > 0) _bridge.RememberOthers();
            LastStepMilliseconds = (System.Diagnostics.Stopwatch.GetTimestamp() - started) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;
        }

        /// <summary>Strains every piece within `radius` of `position`, in N·s.</summary>
        public void ApplyStrain(Vector3 position, float radius, float strain) => ApplyStrain(default, position, radius, strain, false);

        /// <summary>
        /// Strains the pieces of `target` (null: every object) within `radius` of
        /// `position`. With `accumulate` the strain adds to each piece's damage, which
        /// breaks it when the sum reaches its threshold: hit points, or a load over time.
        /// </summary>
        public void ApplyStrain(AgesDestructObject target, Vector3 position, float radius, float strain, bool accumulate)
        {
            if (!IsBuilt) return;
            var s = new AgesDestructStrain
            {
                @object = target,
                node = AgesDestructH.AGES_DESTRUCT_INDEX_NONE,
                flags = accumulate ? AgesDestructH.AGES_DESTRUCT_STRAIN_ACCUMULATE : 0u,
                position = position.ToAges(),
                radius = radius,
                strain = strain,
            };
            AgesCore.Check(Api.strain_apply(Ctx, _world, &s, 1), "strain_apply");
        }

        /// <summary>
        /// A steady load (wind, water, weight) of `strainPerSecond` N·s per second on the
        /// pieces within `radius` of `position`, for one fixed step: call it every
        /// FixedUpdate while the load lasts. Damage adds up until pieces break.
        /// </summary>
        public void ApplyLoad(Vector3 position, float radius, float strainPerSecond, AgesDestructObject target = default) =>
            ApplyStrain(target, position, radius, strainPerSecond * Time.fixedDeltaTime, true);

        // ---- drawing --------------------------------------------------------------

        sealed class DrawGroup
        {
            public readonly List<AgesDestructible> items = new List<AgesDestructible>();
            public readonly DestructDrawBatch batch = new DestructDrawBatch();
        }

        readonly Dictionary<(DestructCollectionAsset, int), DrawGroup> _draw = new Dictionary<(DestructCollectionAsset, int), DrawGroup>();
        readonly List<(DestructCollectionAsset, int)> _stale = new List<(DestructCollectionAsset, int)>();

        /// <summary>Draw calls the last frame took for its destructibles (one per submesh per group).</summary>
        public int LastDrawGroups { get; private set; }

        /// <summary>Draws one group and tells each destructible where its pieces are. The placing runs whether or not this
        /// machine can draw (headless players: <see cref="DestructDrawBatch.CanDraw"/> is false and Draw returns at once).</summary>
        internal static void DrawAndPlace(DestructDrawBatch batch, DestructCollectionAsset collection, List<AgesDestructible> items, int count, int layer)
        {
            batch.Draw(collection, count, layer);
            for (int i = 0; i < items.Count; i++) items[i].Placed(batch.Transforms, i * collection.nodeCount);
        }

        static readonly ProfilerMarker s_GroupMarker = new ProfilerMarker("Ages.Destruct.Group");
        static readonly ProfilerMarker s_WriteMarker = new ProfilerMarker("Ages.Destruct.Write");
        static readonly ProfilerMarker s_DrawMarker = new ProfilerMarker("Ages.Destruct.Draw");

        void LateUpdate()
        {
            if (!IsBuilt || !instancedDrawing) return;
            s_GroupMarker.Begin();
            foreach (var g in _draw.Values) g.items.Clear();
            foreach (var d in _byHandle.Values)
            {
                if (d == null || !d.isActiveAndEnabled || d.collection == null || d.collection.renderMesh == null) continue;
                var key = (d.collection, d.gameObject.layer);
                if (!_draw.TryGetValue(key, out var group)) _draw[key] = group = new DrawGroup();
                group.items.Add(d);
            }
            s_GroupMarker.End();
            int groups = 0;
            _stale.Clear();
            foreach (var kv in _draw)
            {
                var g = kv.Value;
                if (g.items.Count == 0)
                {
                    _stale.Add(kv.Key);
                    continue;
                }
                int count;
                using (s_WriteMarker.Auto()) count = g.batch.Write(this, kv.Key.Item1, g.items);
                using (s_DrawMarker.Auto()) DrawAndPlace(g.batch, kv.Key.Item1, g.items, count, kv.Key.Item2);
                groups++;
            }
            foreach (var key in _stale)
            {
                _draw[key].batch.Dispose();
                _draw.Remove(key);
            }
            LastDrawGroups = groups;
        }

        void OnDestroy()
        {
            foreach (var g in _draw.Values) g.batch.Dispose();
            _draw.Clear();
        }

        /// <summary>Applies a field expression (children before parents) to a target.</summary>
        public void ApplyField(int target, AgesDestructFieldNode[] nodes, ulong seed = 0)
        {
            if (!IsBuilt) return;
            fixed (AgesDestructFieldNode* p = nodes)
            {
                var cmd = new AgesDestructFieldCmd
                {
                    size = (uint)sizeof(AgesDestructFieldCmd),
                    version = AgesDestructH.AGES_DESTRUCT_FIELD_CMD_VERSION,
                    target = target,
                    nodes = new AgesCview { data = p, count = (ulong)nodes.Length, stride = (uint)sizeof(AgesDestructFieldNode) },
                    seed = seed,
                };
                AgesCore.Check(Api.fields_apply(Ctx, _world, &cmd, 1), "fields_apply");
            }
        }

        /// <summary>Runs after the next step, when the pieces it releases exist.</summary>
        public void AfterNextStep(Action action) => _afterStep.Add(action);

        void Flush()
        {
            uint count, remaining;
            do
            {
                fixed (AgesDestructOp* p = _ops)
                    AgesCore.Check(Api.ops_drain(Ctx, _world, p, (uint)_ops.Length, &count, &remaining), "ops_drain");
                for (int i = 0; i < count; i++) Apply(_ops[i]);
            } while (remaining > 0 && count > 0);
            do
            {
                fixed (AgesDestructEvent* p = _events)
                    AgesCore.Check(Api.events_drain(Ctx, _world, p, (uint)_events.Length, &count, &remaining), "events_drain");
                for (int i = 0; i < count; i++)
                {
                    onEvent?.Invoke(_events[i]);
                    if (_byHandle.TryGetValue(_events[i].@object.id, out var d)) d.Notify(_events[i]);
                }
            } while (remaining > 0 && count > 0 && IsBuilt);
        }

        void Apply(in AgesDestructOp op)
        {
            switch (op.kind)
            {
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_CREATE:
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_SET_SHAPES:
                    if (!_objects.TryGetValue(op.user, out var d)) return;
                    var shapes = Shapes(op.body);
                    if (shapes == null) return;
                    if (op.kind == AgesDestructH.AGES_DESTRUCT_OP_BODY_CREATE) _bridge.CreateBody(op, shapes, d.collection);
                    else _bridge.SetShapes(op, shapes, d.collection);
                    break;
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_DESTROY: _bridge.DestroyBody(op.body.id); break;
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_SET_TYPE: _bridge.SetType(op.body.id, op.type); break;
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_SET_VELOCITY:
                    _bridge.SetVelocity(op.body.id, op.linear_velocity, op.angular_velocity);
                    break;
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_SET_TRANSFORM:
                    _bridge.SetTransform(op.body.id, op.transform, op.linear_velocity, op.angular_velocity);
                    break;
                case AgesDestructH.AGES_DESTRUCT_OP_BODY_IMPULSE: _bridge.AddImpulse(op.body.id, op.linear_velocity); break;
                case AgesDestructH.AGES_DESTRUCT_OP_OTHER_SET_VELOCITY:
                    _bridge.RestoreOther(op.user, op.linear_velocity, breakingMomentumKeep);
                    break;
            }
        }

        AgesDestructBodyShape[] Shapes(AgesDestructBody body)
        {
            uint count = 0;
            int r = Api.body_shapes(Ctx, _world, body, null, 0, &count);
            if (r == AgesAbiH.AGES_ERR_INVALID_HANDLE || count == 0) return null;
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "body_shapes");
            var shapes = new AgesDestructBodyShape[count];
            fixed (AgesDestructBodyShape* p = shapes) AgesCore.Check(Api.body_shapes(Ctx, _world, body, p, count, &count), "body_shapes");
            return shapes;
        }
    }

    /// <summary>Steps destruction worlds at the end of FixedUpdate, after AGES Physics.</summary>
    public static class DestructLoop
    {
        struct AgesDestructStep { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        public static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(FixedUpdate)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == typeof(AgesDestructStep))) return;
                list.Add(new PlayerLoopSystem { type = typeof(AgesDestructStep), updateDelegate = Step });
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void Step()
        {
            if (!Application.isPlaying) return;
            if (DestructCollectionBuild.Busy) return;   // workers are inside the library (DestructCollectionBuild.BuildManySteps): no MAIN calls now
            var worlds = AgesDestructionWorld.Worlds;
            for (int i = 0; i < worlds.Count; i++)
            {
                var w = worlds[i];
                if (w != null && w.isActiveAndEnabled && w.autoSimulate) w.Simulate(Time.fixedDeltaTime);
            }
        }
    }
}
