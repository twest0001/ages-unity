// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Jobs;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.Jobs;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.Anim
{
    /// <summary>
    /// Owns the pose buffer and runs the per-frame job chain after Mecanim's
    /// animation pass (before LateUpdate): gather, stages in order, scatter.
    /// </summary>
    [AddComponentMenu("AGES/Animation Core/Animation World")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the player-loop hook finds live worlds here
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesAnimationWorld.png")]
    public sealed class AgesAnimationWorld : MonoBehaviour
    {
        struct AgesAnimationFrame { }

        static readonly List<AgesAnimationWorld> s_Worlds = new List<AgesAnimationWorld>();
        static AgesAnimationWorld s_Instance;
        static readonly ProfilerMarker s_FrameMarker = new ProfilerMarker("AGES.Animation.Frame");

        readonly List<AgesCharacter> _characters = new List<AgesCharacter>();
        readonly List<IAgesStage> _stages = new List<IAgesStage>();
        readonly AgesFrame _frame = new AgesFrame();
        NativeArray<AgesTransform> _poses;
        NativeArray<int> _readMap, _writeMap;
        TransformAccessArray _read, _write;
        bool _layoutDirty = true;

        public IReadOnlyList<AgesCharacter> Characters => _characters;
        public NativeArray<AgesTransform> Poses => _poses;
        /// <summary>The delta time of the frame being (or last) run.</summary>
        public float LastDeltaTime => _frame.DeltaTime;
        /// <summary>Main-thread time of the last frame, jobs and waiting included.</summary>
        public double LastFrameMilliseconds { get; private set; }
        /// <summary>The part of it spent waiting for (and helping with) the jobs.</summary>
        public double LastWaitMilliseconds { get; private set; }
        /// <summary>When off, call Step() yourself (tests, tools, fixed-step hosts).</summary>
        [Tooltip("When off, call Step() yourself (tests, tools, fixed-step hosts).")]
        public bool automatic = true;

        /// <summary>The world new characters join: the first one, else a hidden persistent one.</summary>
        public static AgesAnimationWorld Instance
        {
            get
            {
                if (s_Instance != null) return s_Instance;
                s_Instance = FindAnyObjectByType<AgesAnimationWorld>();
                if (s_Instance == null)
                {
                    var go = new GameObject("AGES Animation World");
                    if (Application.isPlaying) DontDestroyOnLoad(go);
                    s_Instance = go.AddComponent<AgesAnimationWorld>();
                }
                return s_Instance;
            }
        }

        void Awake()
        {
            if (s_Instance == null) s_Instance = this;
            if (!s_Worlds.Contains(this)) s_Worlds.Add(this);
        }

        void OnEnable()
        {
            if (!s_Worlds.Contains(this)) s_Worlds.Add(this);
            if (Application.isPlaying) Install();
        }

        void OnDisable() => s_Worlds.Remove(this);

        void OnDestroy() => Release();

        /// <summary>
        /// Lets every character go and frees the buffers. Destroying the world does
        /// this in Play mode; tools that drive Step() in edit mode call it themselves.
        /// </summary>
        public void Release()
        {
            for (int i = _characters.Count - 1; i >= 0; i--) _characters[i].Leave();
            foreach (var stage in _stages) (stage as IDisposable)?.Dispose();
            _stages.Clear();
            DisposeBuffers();
            s_Worlds.Remove(this);
            if (s_Instance == this) s_Instance = null;
        }

        public void Add(AgesCharacter character)
        {
            if (!_characters.Contains(character)) _characters.Add(character);
            _layoutDirty = true;
        }

        public void Remove(AgesCharacter character)
        {
            if (_characters.Remove(character)) _layoutDirty = true;
        }

        /// <summary>The world's stage of this type, created on first use.</summary>
        public T Stage<T>() where T : class, IAgesStage, new()
        {
            foreach (var s in _stages)
                if (s is T found) return found;
            var stage = new T();
            int at = 0;
            while (at < _stages.Count && _stages[at].Order <= stage.Order) at++;
            _stages.Insert(at, stage);
            return stage;
        }

        /// <summary>Marks the buffers for rebuilding (a modifier or character changed).</summary>
        public void Invalidate() => _layoutDirty = true;

        static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != typeof(PreLateUpdate)) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == typeof(AgesAnimationFrame))) return;
                int at = list.FindIndex(s => s.type == typeof(PreLateUpdate.DirectorUpdateAnimationEnd));
                var system = new PlayerLoopSystem { type = typeof(AgesAnimationFrame), updateDelegate = RunAll };
                list.Insert(at < 0 ? 0 : at + 1, system);
                phase.subSystemList = list.ToArray();
                PlayerLoop.SetPlayerLoop(loop);
                return;
            }
        }

        static void RunAll()
        {
            if (!Application.isPlaying) return;
            for (int i = 0; i < s_Worlds.Count; i++)
            {
                var world = s_Worlds[i];
                if (world == null || !world.automatic) continue;
                try { world.Step(Time.deltaTime); }
                catch (Exception e) { Debug.LogException(e, world); }
            }
        }

        /// <summary>Runs one animation frame now.</summary>
        public void Step(float deltaTime)
        {
            if (_characters.Count == 0) return;
            long start = System.Diagnostics.Stopwatch.GetTimestamp();
            using (s_FrameMarker.Auto())
            {
                if (_layoutDirty) Rebuild();
                _frame.World = this;
                _frame.DeltaTime = deltaTime;
                _frame.Poses = _poses;
                _frame.Characters = _characters;

                for (int i = 0; i < _characters.Count; i++) _characters[i].PrepareFrame(_frame);
                for (int i = 0; i < _stages.Count; i++) _stages[i].Prepare(_frame);
                // A stage or character may have changed the layout while preparing.
                if (_layoutDirty) { Rebuild(); _frame.Poses = _poses; }

                JobHandle job = default;
                long wait = 0;
                try
                {
                    if (_read.length > 0) job = new AgesGatherJob { PoseIndex = _readMap, Poses = _poses }.ScheduleReadOnly(_read, 64);
                    for (int i = 0; i < _stages.Count; i++) job = _stages[i].Schedule(_frame, job);
                    if (_write.length > 0) job = new AgesScatterJob { PoseIndex = _writeMap, Poses = _poses }.Schedule(_write, job);
                }
                finally
                {
                    // Also when a stage throws: nothing may stay in flight on the buffers.
                    wait = System.Diagnostics.Stopwatch.GetTimestamp();
                    job.Complete();
                }
                LastWaitMilliseconds = (System.Diagnostics.Stopwatch.GetTimestamp() - wait) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;

                for (int i = 0; i < _stages.Count; i++) _stages[i].Completed(_frame);
                for (int i = _characters.Count - 1; i >= 0; i--) _characters[i].FrameCompleted(_frame);
            }
            AgesHost.DrainLog();
            LastFrameMilliseconds = (System.Diagnostics.Stopwatch.GetTimestamp() - start) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;
        }

        void Rebuild()
        {
            DisposeBuffers();
            _layoutDirty = false;
            int total = 0;
            for (int i = 0; i < _characters.Count; i++)
            {
                var c = _characters[i];
                c.WorldIndex = i;
                c.PoseOffset = total;
                total += c.skeleton.BoneCount;
            }
            _poses = new NativeArray<AgesTransform>(Math.Max(1, total), Allocator.Persistent);
            var read = new List<Transform>();
            var readMap = new List<int>();
            var write = new List<Transform>();
            var writeMap = new List<int>();
            foreach (var c in _characters)
            {
                var skeleton = c.skeleton;
                for (int b = 0; b < skeleton.BoneCount; b++)
                {
                    var rest = skeleton.restPose[b];
                    _poses[c.PoseOffset + b] = AgesPose.Make(rest.position, rest.rotation, rest.scale);
                    var bone = c.Bones[b];
                    if (b == 0 || bone == null) continue; // the root belongs to the game (root motion)
                    // Start from what is on screen, not from the reference pose.
                    _poses[c.PoseOffset + b] = AgesPose.Make(bone);
                    write.Add(bone);
                    writeMap.Add(c.PoseOffset + b);
                    if (c.PoseFromTransforms)
                    {
                        read.Add(bone);
                        readMap.Add(c.PoseOffset + b);
                    }
                }
            }
            _read = new TransformAccessArray(read.ToArray());
            _write = new TransformAccessArray(write.ToArray());
            _readMap = new NativeArray<int>(readMap.ToArray(), Allocator.Persistent);
            _writeMap = new NativeArray<int>(writeMap.ToArray(), Allocator.Persistent);
        }

        void DisposeBuffers()
        {
            if (_poses.IsCreated) _poses.Dispose();
            if (_readMap.IsCreated) _readMap.Dispose();
            if (_writeMap.IsCreated) _writeMap.Dispose();
            if (_read.isCreated) _read.Dispose();
            if (_write.isCreated) _write.Dispose();
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void DisposeBeforeReload() => UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += () =>
        {
            foreach (var world in Resources.FindObjectsOfTypeAll<AgesAnimationWorld>()) world.DisposeBuffers();
        };
#endif
    }
}
