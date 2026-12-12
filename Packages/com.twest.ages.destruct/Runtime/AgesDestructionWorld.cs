// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Physics;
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

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly List<AgesDestructionWorld> s_Worlds = new List<AgesDestructionWorld>();
        public static IReadOnlyList<AgesDestructionWorld> Worlds => s_Worlds;

        AgesDestructWorld _world;
        IDestructPhysics _bridge;
        ulong _nextUser = 1;
        readonly Dictionary<ulong, AgesDestructible> _objects = new Dictionary<ulong, AgesDestructible>();
        readonly List<AgesDestructBodyState> _states = new List<AgesDestructBodyState>();
        readonly List<AgesDestructContact> _contacts = new List<AgesDestructContact>();
        readonly List<Action> _afterStep = new List<Action>();
        readonly AgesDestructOp[] _ops = new AgesDestructOp[64];
        readonly AgesDestructEvent[] _events = new AgesDestructEvent[64];

        public bool IsBuilt => _world.id != 0;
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
            _bridge = new PhysBridge(physicsWorld);
            s_Worlds.Add(this);
        }

        public void Teardown()
        {
            if (!IsBuilt) return;
            foreach (var d in new List<AgesDestructible>(_objects.Values))
                if (d != null) Remove(d);
            _bridge.Clear();
            AgesCore.Check(Api.world_destroy(Ctx, _world), "world_destroy");
            _world = default;
            _objects.Clear();
            s_Worlds.Remove(this);
        }

        internal void Add(AgesDestructible d)
        {
            Build();
            d.collection.Register();
            ulong user = _nextUser++;
            var t = d.transform;
            if ((t.lossyScale - Vector3.one).sqrMagnitude > 1e-4f)
                Debug.LogWarning($"[ages:destruct] {d.name}: scale is ignored. Bake it into the collection's mesh.", d);
            var desc = new AgesDestructObjectDesc
            {
                size = (uint)sizeof(AgesDestructObjectDesc),
                version = AgesDestructH.AGES_DESTRUCT_OBJECT_DESC_VERSION,
                asset_id = d.collection.AssetId,
                user = user,
                transform = DestructConvert.Pose(t.position, t.rotation),
                flags = d.Flags,
                damage_scale = d.damageScale,
            };
            AgesDestructObject created;
            AgesCore.Check(Api.object_create(Ctx, _world, &desc, &created), "object_create");
            _objects[user] = d;
            d.Bind(this, created, user);
            Flush();
        }

        internal void Remove(AgesDestructible d)
        {
            if (!IsBuilt || d.Handle.id == 0) return;
            AgesCore.Check(Api.object_destroy(Ctx, _world, d.Handle), "object_destroy");
            Flush();
            _objects.Remove(d.User);
            d.Bind(null, default, 0);
        }

        /// <summary>Called once after each physics step.</summary>
        public void Simulate(float dt)
        {
            if (!IsBuilt || physicsWorld == null || !physicsWorld.IsBuilt) return;
            _bridge.ReadStates(_states);
            if (_states.Count > 0)
            {
                var a = _states.ToArray();
                fixed (AgesDestructBodyState* p = a) AgesCore.Check(Api.bodies_set_state(Ctx, _world, p, (uint)a.Length), "bodies_set_state");
            }
            _bridge.ReadContacts(_contacts);
            if (_contacts.Count > 0)
            {
                var a = _contacts.ToArray();
                fixed (AgesDestructContact* p = a) AgesCore.Check(Api.contacts_add(Ctx, _world, p, (uint)a.Length), "contacts_add");
            }
            var step = new AgesDestructStepDesc
            {
                size = (uint)sizeof(AgesDestructStepDesc),
                version = AgesDestructH.AGES_DESTRUCT_STEP_DESC_VERSION,
                dt = dt,
            };
            AgesCore.Check(Api.step(Ctx, _world, &step), "step");
            Flush();
            if (_afterStep.Count > 0)
            {
                foreach (var action in _afterStep) action();
                _afterStep.Clear();
                Flush();
            }
            if (breakingMomentumKeep > 0) _bridge.RememberOthers();
        }

        /// <summary>Strains every piece within `radius` of `position`, in N·s.</summary>
        public void ApplyStrain(Vector3 position, float radius, float strain)
        {
            if (!IsBuilt) return;
            var s = new AgesDestructStrain
            {
                node = AgesDestructH.AGES_DESTRUCT_INDEX_NONE,
                position = position.ToAges(),
                radius = radius,
                strain = strain,
            };
            AgesCore.Check(Api.strain_apply(Ctx, _world, &s, 1), "strain_apply");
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
                    foreach (var d in _objects.Values)
                        if (d.Handle.id == _events[i].@object.id)
                        {
                            d.Notify(_events[i]);
                            break;
                        }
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
            var worlds = AgesDestructionWorld.Worlds;
            for (int i = 0; i < worlds.Count; i++)
            {
                var w = worlds[i];
                if (w != null && w.isActiveAndEnabled && w.autoSimulate) w.Simulate(Time.fixedDeltaTime);
            }
        }
    }
}
