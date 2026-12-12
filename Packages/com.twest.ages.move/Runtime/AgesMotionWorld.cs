// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Jobs;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Move
{
    public enum AgesSpeculation { PreviousTick = 1, Clear = 2 }

    /// <summary>
    /// Steps every motor with one fixed tick: right after scripts' FixedUpdate and
    /// before physics, in query rounds answered by Unity's batched queries. Motors
    /// join the first world in the scene (one is made if there is none).
    /// </summary>
    [AddComponentMenu("AGES/Movement/Motion World")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/World.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesMotionWorld : MonoBehaviour
    {
        [Header("Simulation")]
        [Range(2, 512), Tooltip("Ticks kept for rollback (rounded up to a power of two).")]
        public int historyCapacity = 64;
        [Range(1, 32), Tooltip("Query batches a tick may use before a character gives up and keeps its start state.")]
        public int maxQueryRounds = 16;
        [Tooltip("What an unanswered query is guessed to return. Changes only the number of rounds, never results.")]
        public AgesSpeculation speculation = AgesSpeculation.PreviousTick;
        [Tooltip("Keep what prediction needs: remote input buffers and corrections. A network adapter sets this.")]
        public bool networked;
        [Tooltip("Characters block each other (inside the library, deterministically).")]
        public bool characterCollision = true;
        [Tooltip("Layers characters collide with.")]
        public LayerMask queryLayers = Physics.DefaultRaycastLayers;
        [AgesUnit("s"), Min(0), Tooltip("0 = Time.fixedDeltaTime.")]
        public float tickSeconds;
        [Tooltip("Step in FixedUpdate. Off: call Step() yourself.")]
        public bool automatic = true;

        // ------------------------------------------------------------- state

        public AgesMoveWorld Handle => _world;
        public bool IsCreated => _world.id != 0;
        /// <summary>
        /// True while a correction is being simulated again: events repeat, so skip
        /// one-shot effects.
        /// </summary>
        public bool IsResimulating { get; private set; }
        /// <summary>The next tick to simulate.</summary>
        public long Tick => _tick;
        public float TickSeconds => _dt;
        public IReadOnlyList<AgesCharacterMotor> Motors => _motors;
        /// <summary>Host query batches the last tick used.</summary>
        public int LastBatches { get; private set; }
        /// <summary>Queries answered in the last tick.</summary>
        public int LastQueries { get; private set; }
        public int MaxBatches { get; private set; }
        public double AverageBatches => _ticks == 0 ? 0 : _batchSum / (double)_ticks;
        public int BudgetExceededTotal { get; private set; }
        /// <summary>Set by the debugger: keeps the last tick's queries in <see cref="Queries"/>.</summary>
        [Tooltip("Set by the debugger: keeps the last tick's queries in Queries.")]
        public bool recordQueries;
        public readonly List<AgesQueryRecord> Queries = new List<AgesQueryRecord>();

        public event Action<AgesCharacterMotor, AgesMoveEvent> MoveEvent;
        /// <summary>Before inputs are written: AI and scripted drivers act here.</summary>
        public event Action<AgesMotionWorld> BeforeTick;
        public event Action<AgesMotionWorld> AfterTick;

        public static readonly List<AgesMotionWorld> Active = new List<AgesMotionWorld>();

        AgesMoveWorld _world;
        long _tick, _ticks, _batchSum;
        float _dt;
        QueryRunner _runner;
        readonly List<AgesCharacterMotor> _motors = new List<AgesCharacterMotor>();
        readonly Dictionary<ulong, AgesCharacterMotor> _byHandle = new Dictionary<ulong, AgesCharacterMotor>();

        NativeArray<AgesMoveInputWrite> _inputs;
        NativeArray<AgesMoveBodyPose> _poses;
        NativeArray<AgesMoveEvent> _events;
        NativeArray<AgesMoveSyncState> _states;
        NativeArray<AgesMoveCharacter> _list;
        NativeArray<AgesTransform> _presented;
        int _count;

        static readonly ProfilerMarker s_Tick = new ProfilerMarker("Ages.Move.Tick");
        static readonly ProfilerMarker s_Present = new ProfilerMarker("Ages.Move.Present");

        public static AgesMotionWorld For(AgesCharacterMotor motor)
        {
            if (motor.world != null) return motor.world;
            if (Active.Count > 0) return Active[0];
            var existing = FindAnyObjectByType<AgesMotionWorld>();
            if (existing != null) return existing;
            return new GameObject("AGES Motion World").AddComponent<AgesMotionWorld>();
        }

        void OnEnable()
        {
            if (!Application.isPlaying) return;
            Active.Add(this);
            Create();
        }

        void OnDisable()
        {
            Active.Remove(this);
            Release();
        }

        // ------------------------------------------------------------- lifecycle

        /// <summary>Opens the library and creates the native world. Safe to call twice.</summary>
        public void Create()
        {
            if (IsCreated) return;
            var handle = MoveSystem.Open();
            handle.Closed -= OnClosed;
            handle.Closed += OnClosed;
            _dt = tickSeconds > 0 ? tickSeconds : Time.fixedDeltaTime;
            var desc = new AgesMoveWorldDesc
            {
                size = (uint)sizeof(AgesMoveWorldDesc), version = AgesMoveH.AGES_MOVE_WORLD_DESC_VERSION,
                tick_seconds = _dt, first_tick = 0,
                flags = (characterCollision ? AgesMoveH.AGES_MOVE_WORLD_CHARACTER_COLLISION : 0u) |
                        (networked ? AgesMoveH.AGES_MOVE_WORLD_NETWORKED : 0u),
                history_capacity = (uint)Mathf.NextPowerOfTwo(Mathf.Clamp(historyCapacity, 2, 512)),
                max_query_rounds = (uint)maxQueryRounds, speculation = (int)speculation,
            };
            AgesMoveWorld world;
            AgesCore.Check(handle.Api.world_create(handle.Context, &desc, &world), "world_create");
            _world = world;
            _tick = 0;
            _ticks = _batchSum = 0;
            MaxBatches = 0;
            BudgetExceededTotal = 0;
            _runner = new QueryRunner();
            foreach (var m in _motors)
            {
                m.Left();
                Join(m);
            }
        }

        public void Release()
        {
            if (_runner == null) return;
            var handle = MoveSystem.Handle;
            if (handle.IsAttached && IsCreated)
            {
                handle.Complete();
                handle.Api.world_destroy(handle.Context, _world);
            }
            Forget();
        }

        void OnClosed() => Forget();

        void Forget()
        {
            _world = default;
            foreach (var m in _motors) m.Left();
            _byHandle.Clear();
            _runner?.Dispose();
            _runner = null;
            Dispose(ref _inputs);
            Dispose(ref _poses);
            Dispose(ref _events);
            Dispose(ref _states);
            Dispose(ref _list);
            Dispose(ref _presented);
            _count = 0;
        }

        static void Dispose<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
        }

        // ------------------------------------------------------------- motors

        /// <summary>The motor joins at the next tick.</summary>
        public void Add(AgesCharacterMotor motor)
        {
            if (_motors.Contains(motor)) return;
            if (motor.world != null && motor.world != this) motor.world.Remove(motor);
            motor.world = this;
            motor.CacheCapsule();
            _motors.Add(motor);
            if (IsCreated) Join(motor);
        }

        public void Remove(AgesCharacterMotor motor)
        {
            if (!_motors.Remove(motor)) return;
            if (motor.IsRegistered && IsCreated && MoveSystem.Handle.IsAttached)
            {
                MoveSystem.Handle.Complete();
                MoveSystem.Handle.Api.character_destroy(MoveSystem.Handle.Context, motor.Handle);
                _byHandle.Remove(motor.Handle.id);
            }
            motor.Left();
        }

        void Join(AgesCharacterMotor motor)
        {
            if (motor.movementSet == null)
            {
                Debug.LogWarning($"[ages] {motor.name} has no movement set; it does not move.", motor);
                return;
            }
            try
            {
                motor.movementSet.Register();
                var desc = motor.Describe((uint)queryLayers.value);
                AgesMoveCharacter handle;
                AgesCore.Check(MoveSystem.Handle.Api.character_create(MoveSystem.Handle.Context, _world, &desc, &handle), "character_create");
                motor.Handle = handle;
                motor.State = new AgesMoveSyncState
                {
                    position = desc.position, orientation = desc.orientation,
                    mode = desc.start_mode != 0 ? desc.start_mode : AgesMoveConvert.Name(motor.movementSet.defaultMode),
                };
                _byHandle[handle.id] = motor;
                motor.JoinRootMotion();
                motor.FlushPending();
            }
            catch (AgesException e)
            {
                Debug.LogWarning($"[ages] {motor.name} could not join the motion world: {e.Message}", motor);
            }
        }

        // ------------------------------------------------------------- tick

        /// <summary>Simulate one tick. Main thread.</summary>
        public void Step()
        {
            if (!IsCreated) Create();
            using (s_Tick.Auto())
            {
                BeforeTick?.Invoke(this);
                Run(_tick, 0);
                _tick++;
                AfterTick?.Invoke(this);
            }
        }

        void Run(long tick, uint flags)
        {
            var handle = MoveSystem.Handle;
            handle.Complete();
            Physics.SyncTransforms();
            bool resim = (flags & AgesMoveH.AGES_MOVE_TICK_RESIM) != 0;
            if (!resim)
            {
                WriteBodies(tick);
                WriteInputs();
            }

            uint count = 0;
            AgesCore.Check(handle.Api.tick_begin(handle.Context, _world, tick, flags, &count), "tick_begin");
            _count = (int)count;
            if (recordQueries) Queries.Clear();
            int queries = 0;
            try
            {
                LastBatches = _runner.Run(_world, _count, maxQueryRounds, characterCollision, tick * 2 + (resim ? 1 : 0),
                    recordQueries ? Queries : null, ref queries);
            }
            finally
            {
                // A tick that started must end, or the world stays stuck in it.
                End(handle);
            }
            LastQueries = queries;
            _ticks++;
            _batchSum += LastBatches;
            if (LastBatches > MaxBatches) MaxBatches = LastBatches;
        }

        void End(SystemHandle<AgesMoveApi> handle)
        {
            int events = _count * (int)AgesMoveH.AGES_MOVE_MAX_EVENTS_PER_TICK;
            AgesCore.Reserve(ref _events, events);
            AgesCore.Reserve(ref _states, _count);
            AgesCore.Reserve(ref _list, _count);
            var view = AgesCore.View(_events);
            uint written = 0;
            AgesCore.Check(handle.Api.tick_end(handle.Context, _world, &view, &written), "tick_end");
            if (_count > 0)
            {
                var states = AgesCore.View(_states);
                AgesCore.Check(handle.Api.sync_states(handle.Context, _world, &states), "sync_states");
                uint listed = 0;
                AgesCore.Check(handle.Api.characters_list(handle.Context, _world,
                    (AgesMoveCharacter*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(_list),
                    (uint)_list.Length, &listed), "characters_list");
                for (int i = 0; i < _count && i < listed; i++)
                    if (_byHandle.TryGetValue(_list[i].id, out var motor))
                        motor.Apply(_states[i]);
            }
            for (int i = 0; i < written; i++)
            {
                var e = _events[i];
                if (e.kind == AgesMoveH.AGES_MOVE_EVENT_QUERY_BUDGET) BudgetExceededTotal++;
                if (!_byHandle.TryGetValue(e.character.id, out var motor)) continue;
                motor.Dispatch(e);
                MoveEvent?.Invoke(motor, e);
            }
        }

        void WriteInputs()
        {
            if (_motors.Count == 0) return;
            AgesCore.Reserve(ref _inputs, _motors.Count);
            int n = 0;
            for (int i = 0; i < _motors.Count; i++)
            {
                var m = _motors[i];
                if (!m.IsRegistered || !m.LocalInput) continue;
                _inputs[n++] = new AgesMoveInputWrite { character = m.Handle, tick = AgesMoveH.AGES_MOVE_NO_TICK, input = m.ConsumeInput() };
            }
            if (n == 0) return;
            var handle = MoveSystem.Handle;
            AgesCore.Check(handle.Api.inputs_write(handle.Context,
                (AgesMoveInputWrite*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(_inputs), (uint)n), "inputs_write");
        }

        void WriteBodies(long tick)
        {
            var bodies = AgesMotionBody.All;
            if (bodies.Count == 0) return;
            AgesCore.Reserve(ref _poses, bodies.Count);
            int n = 0;
            for (int i = 0; i < bodies.Count; i++)
                if (bodies[i] != null) _poses[n++] = bodies[i].Sample(_dt);
            var handle = MoveSystem.Handle;
            AgesCore.Check(handle.Api.bodies_write(handle.Context, _world, tick,
                (AgesMoveBodyPose*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(_poses), (uint)n), "bodies_write");
        }

        // ------------------------------------------------------------- prediction

        /// <summary>
        /// Rolls back to the start of `from` and simulates up to the present again,
        /// with moving bodies put where they were (used by the network adapter).
        /// </summary>
        public void Resimulate(long from)
        {
            if (!IsCreated || from < 0 || from >= _tick) return;
            var handle = MoveSystem.Handle;
            handle.Complete();
            AgesCore.Check(handle.Api.resim_begin(handle.Context, _world, from), "resim_begin");
            var bodies = AgesMotionBody.All;
            var saved = new (Vector3, Quaternion)[bodies.Count];
            for (int i = 0; i < bodies.Count; i++) saved[i] = (bodies[i].transform.position, bodies[i].transform.rotation);
            try
            {
                IsResimulating = true;
                for (long t = from; t < _tick; t++)
                {
                    for (int i = 0; i < bodies.Count; i++)
                    {
                        var pose = new AgesMoveBodyPose();
                        if (handle.Api.body_pose_at(handle.Context, _world, bodies[i].Id, t, &pose) >= 0)
                            bodies[i].transform.SetPositionAndRotation(pose.position.ToUnity(), pose.rotation.ToUnity());
                    }
                    Run(t, AgesMoveH.AGES_MOVE_TICK_RESIM);
                }
            }
            finally
            {
                IsResimulating = false;
                for (int i = 0; i < bodies.Count; i++) bodies[i].transform.SetPositionAndRotation(saved[i].Item1, saved[i].Item2);
                Physics.SyncTransforms();
            }
        }

        // ------------------------------------------------------------- presentation

        /// <summary>Move each visual child between the last two ticks.</summary>
        public void Present(float alpha, float frameSeconds)
        {
            if (!IsCreated || _count == 0 || !_list.IsCreated) return;
            using (s_Present.Auto())
            {
                MoveSystem.Handle.Complete();
                AgesCore.Reserve(ref _presented, _count);
                const int Batch = 32;
                new PresentJob
                {
                    World = _world, Alpha = Mathf.Clamp01(alpha), FrameSeconds = frameSeconds, Count = _count, BatchSize = Batch,
                    Transforms = _presented,
                }.Schedule((_count + Batch - 1) / Batch, 1).Complete();
                for (int i = 0; i < _count; i++)
                {
                    if (!_byHandle.TryGetValue(_list[i].id, out var motor) || motor.visual == null) continue;
                    var t = _presented[i];
                    Quaternion rotation = t.rot.ToUnity();
                    Vector3 centre = t.pos.ToUnity();
                    // The visual keeps its local offset from the capsule centre.
                    Vector3 root = centre - rotation * Vector3.Scale(motor.Capsule.center, motor.transform.lossyScale);
                    Matrix4x4 at = Matrix4x4.TRS(root, rotation, motor.transform.lossyScale);
                    motor.visual.SetPositionAndRotation(at.MultiplyPoint3x4(motor.VisualOffset), rotation * motor.VisualRotation);
                }
            }
        }

        public bool TryGetStats(out AgesMoveWorldStats stats)
        {
            var s = new AgesMoveWorldStats { size = (uint)sizeof(AgesMoveWorldStats), version = AgesMoveH.AGES_MOVE_WORLD_STATS_VERSION };
            bool ok = IsCreated && MoveSystem.Handle.IsAttached &&
                      MoveSystem.Handle.Api.world_stats(MoveSystem.Handle.Context, _world, &s) >= 0;
            stats = s;
            return ok;
        }

        // ------------------------------------------------------------- player loop

        struct AgesMotionTick { }
        struct AgesMotionPresent { }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type == typeof(FixedUpdate))
                    Insert(ref phase, typeof(FixedUpdate.ScriptRunBehaviourFixedUpdate), true, typeof(AgesMotionTick), TickAll);
                else if (phase.type == typeof(PreLateUpdate))
                    Insert(ref phase, typeof(PreLateUpdate.ScriptRunBehaviourLateUpdate), false, typeof(AgesMotionPresent), PresentAll);
            }
            PlayerLoop.SetPlayerLoop(loop);
        }

        static void Insert(ref PlayerLoopSystem phase, Type anchor, bool after, Type marker, PlayerLoopSystem.UpdateFunction run)
        {
            var list = new List<PlayerLoopSystem>(phase.subSystemList);
            if (list.Exists(s => s.type == marker)) return;
            int at = list.FindIndex(s => s.type == anchor);
            at = at < 0 ? 0 : after ? at + 1 : at;
            list.Insert(at, new PlayerLoopSystem { type = marker, updateDelegate = run });
            phase.subSystemList = list.ToArray();
        }

        static void TickAll()
        {
            for (int i = 0; i < Active.Count; i++)
                if (Active[i].automatic && Application.isPlaying) Active[i].Step();
        }

        static void PresentAll()
        {
            if (!Application.isPlaying) return;
            float alpha = Time.fixedDeltaTime > 0 ? (Time.time - Time.fixedTime) / Time.fixedDeltaTime : 1f;
            for (int i = 0; i < Active.Count; i++)
                if (Active[i].automatic) Active[i].Present(alpha, Time.deltaTime);
        }
    }
}
