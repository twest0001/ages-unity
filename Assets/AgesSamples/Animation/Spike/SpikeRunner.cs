// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Text;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Jobs;
using UnityEngine.Playables;

namespace Ages.Samples.AnimSpike
{
    /// <summary>The 65-bone test skeleton: a root with eight chains of eight bones.</summary>
    public static class SpikeSkeleton
    {
        public const int Chains = 8, ChainLength = 8, Bones = 1 + Chains * ChainLength;

        public static Transform[] Build(Transform parent)
        {
            var bones = new Transform[Bones];
            bones[0] = Child("root", parent, Vector3.up);
            for (int c = 0; c < Chains; c++)
            {
                var at = bones[0];
                for (int i = 0; i < ChainLength; i++)
                {
                    var offset = i == 0 ? Quaternion.Euler(0, c * 45f, 0) * new Vector3(0.1f, 0, 0) : new Vector3(0, 0.12f, 0);
                    at = bones[1 + c * ChainLength + i] = Child($"c{c}_{i}", at, offset);
                }
            }
            return bones;
        }

        static Transform Child(string name, Transform parent, Vector3 position)
        {
            var t = new GameObject(name).transform;
            t.SetParent(parent, false);
            t.localPosition = position;
            return t;
        }
    }

    /// <summary>
    /// Spike 0 (DESIGN 9.1) in a player build: frame time for Mode A per character,
    /// Mode A batched and Mode B, with controls that leave out the native call.
    /// Command line: -spikeLib &lt;libages_animspike.so&gt; -spikeOut &lt;report.md&gt;
    /// </summary>
    public unsafe class SpikeRunner : MonoBehaviour
    {
        public AnimationClip clip;

        enum Mode { Idle, Mecanim, ANoCall, A, BNoCall, B, C }

        const int Warmup = 40, Measured = 120, Rounds = 3, Batch = 8;
        const float Duration = 0.3f;

        readonly List<GameObject> _characters = new List<GameObject>();
        readonly List<PlayableGraph> _graphs = new List<PlayableGraph>();
        readonly List<NativeArray<TransformStreamHandle>> _handles = new List<NativeArray<TransformStreamHandle>>();
        NativeArray<AgesTransform> _src, _dst, _from;
        NativeArray<int> _burst;
        TransformAccessArray _access;
        SpikeFrame* _frame;
        Mode _mode;
        int _tick;

        IEnumerator Start()
        {
            string lib = Arg("-spikeLib"), report = Arg("-spikeOut");
            SystemHandle<SpikeApi> handle = null;
            try { handle = SpikeNative.Open(lib); }
            catch (Exception e) { Debug.LogException(e); Application.Quit(1); }
            if (handle == null) yield break;

            QualitySettings.vSyncCount = 0;
            Application.targetFrameRate = -1;
            Allocate();
            _burst = new NativeArray<int>(1, Allocator.Persistent);
            int defaultWorkers = JobsUtility.JobWorkerCount;
            var counts = new[] { 100, 300, 1000 };
            // key: (workers, count, mode) -> best median frame time in ms over the rounds
            var best = new Dictionary<(int, int, Mode), double>();
            var times = new double[Measured];

            for (int round = 0; round < Rounds; round++)
                foreach (int workers in new[] { defaultWorkers, 0 })
                {
                    JobsUtility.JobWorkerCount = workers;
                    foreach (int count in counts)
                        foreach (Mode mode in Enum.GetValues(typeof(Mode)))
                        {
                            if (mode == Mode.Idle && count != counts[0]) continue;
                            Create(mode, mode == Mode.Idle ? 0 : count);
                            for (int i = 0; i < Warmup; i++) yield return null;
                            double last = Time.realtimeSinceStartupAsDouble;
                            for (int i = 0; i < Measured; i++)
                            {
                                yield return null;
                                double now = Time.realtimeSinceStartupAsDouble;
                                times[i] = (now - last) * 1000.0;
                                last = now;
                            }
                            if (mode != Mode.Idle) Verify(mode);
                            Destroy();
                            Array.Sort(times);
                            var key = (workers, count, mode);
                            double median = times[Measured / 2];
                            best[key] = best.TryGetValue(key, out var b) ? math.min(b, median) : median;
                        }
                }
            JobsUtility.JobWorkerCount = defaultWorkers;
            File.WriteAllText(report, Format(best, defaultWorkers, counts));
            Debug.Log("AGES-PASS anim spike0 measured");
            _burst.Dispose();
            Free();
            handle.Close();
            Application.Quit(0);
        }

        // Iterator methods cannot use pointers in C# 9, so these stay outside Start.
        void Allocate() => _frame = (SpikeFrame*)UnsafeUtility.Malloc(sizeof(SpikeFrame), 16, Allocator.Persistent);

        void Free()
        {
            UnsafeUtility.Free(_frame, Allocator.Persistent);
            _frame = null;
        }

        static string Arg(string name)
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, name);
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : null;
        }

        void Create(Mode mode, int count)
        {
            _mode = mode;
            _tick = 0;
            _burst[0] = -1;
            int total = math.max(1, count) * SpikeSkeleton.Bones;
            _src = new NativeArray<AgesTransform>(total, Allocator.Persistent);
            _dst = new NativeArray<AgesTransform>(total, Allocator.Persistent);
            _from = new NativeArray<AgesTransform>(total, Allocator.Persistent);
            *_frame = new SpikeFrame
            {
                src = (AgesTransform*)_src.GetUnsafePtr(),
                dst = (AgesTransform*)_dst.GetUnsafePtr(),
                from = (AgesTransform*)_from.GetUnsafePtr(),
                boneCount = SpikeSkeleton.Bones,
                characterCount = (uint)count,
                duration = Duration,
            };
            var transforms = new List<Transform>(total);
            var offset = Quaternion.Euler(0, 30, 0);
            for (int c = 0; c < count; c++)
            {
                var go = new GameObject("ch" + c);
                go.transform.position = new Vector3(c % 40, 0, c / 40);
                _characters.Add(go);
                var bones = SpikeSkeleton.Build(go.transform);
                for (int b = 0; b < bones.Length; b++)
                {
                    SpikePose.Set((AgesTransform*)_from.GetUnsafePtr() + c * SpikeSkeleton.Bones + b,
                        bones[b].localPosition + new Vector3(0.02f, 0, 0), bones[b].localRotation * offset, bones[b].localScale);
                    transforms.Add(bones[b]);
                }
                if (mode == Mode.C) continue;
                var animator = go.AddComponent<Animator>();
                animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
                var graph = PlayableGraph.Create("spike");
                graph.SetTimeUpdateMode(DirectorUpdateMode.GameTime);
                var output = AnimationPlayableOutput.Create(graph, "out", animator);
                var play = AnimationClipPlayable.Create(graph, clip);
                play.SetTime(c * 0.031);
                if (mode == Mode.A || mode == Mode.ANoCall)
                {
                    var handles = new NativeArray<TransformStreamHandle>(SpikeSkeleton.Bones, Allocator.Persistent);
                    for (int b = 0; b < bones.Length; b++) handles[b] = animator.BindStreamTransform(bones[b]);
                    _handles.Add(handles);
                    var job = new SpikeAnimationJob
                    {
                        Handles = handles, Frame = _frame, BurstFlag = (int*)_burst.GetUnsafePtr(),
                        Character = c, CallNative = (byte)(mode == Mode.A ? 1 : 0),
                    };
                    var script = AnimationScriptPlayable.Create(graph, job, 1);
                    graph.Connect(play, 0, script, 0);
                    script.SetInputWeight(0, 1f);
                    output.SetSourcePlayable(script);
                }
                else output.SetSourcePlayable(play);
                graph.Play();
                _graphs.Add(graph);
            }
            if (mode == Mode.B || mode == Mode.BNoCall || mode == Mode.C)
                _access = new TransformAccessArray(transforms.ToArray());
        }

        void Update()
        {
            if (_frame == null) return;
            _frame->time = (_tick++ % 18) / 60f;
        }

        void LateUpdate()
        {
            if (_frame == null || !_access.isCreated) return;
            int batches = ((int)_frame->characterCount + Batch - 1) / Batch;
            JobHandle job;
            if (_mode == Mode.C)
            {
                job = new SpikeRangeJob { Frame = _frame, BatchSize = Batch, Sample = 1 }.Schedule(batches, 1);
                job = new SpikeRangeJob { Frame = _frame, BatchSize = Batch }.Schedule(batches, 1, job);
                job = new SpikeScatterJob { Poses = _frame->dst }.Schedule(_access, job);
            }
            else
            {
                job = new SpikeGatherJob { Poses = _frame->src }.ScheduleReadOnly(_access, 64);
                if (_mode == Mode.B)
                {
                    job = new SpikeRangeJob { Frame = _frame, BatchSize = Batch }.Schedule(batches, 1, job);
                    job = new SpikeScatterJob { Poses = _frame->dst }.Schedule(_access, job);
                }
                else job = new SpikeScatterJob { Poses = _frame->src }.Schedule(_access, job);
            }
            job.Complete();
        }

        /// <summary>The work really happened: the poses moved, and Mode A ran as Burst code.</summary>
        void Verify(Mode mode)
        {
            if ((mode == Mode.A || mode == Mode.ANoCall) && _burst[0] != 1)
                Debug.LogError($"AGES-FAIL anim spike0 {mode}: animation job did not run as Burst code ({_burst[0]})");
            if (mode == Mode.A || mode == Mode.B || mode == Mode.C)
            {
                bool changed = false;
                for (int i = 0; i < SpikeSkeleton.Bones && !changed; i++)
                {
                    var a = _src[i].rot;
                    var b = _dst[i].rot;
                    changed = math.abs(a.x - b.x) + math.abs(a.y - b.y) + math.abs(a.z - b.z) > 1e-6f;
                }
                if (!changed) Debug.LogError($"AGES-FAIL anim spike0 {mode}: native call left the pose unchanged");
            }
        }

        void Destroy()
        {
            _mode = Mode.Idle;
            if (_access.isCreated) _access.Dispose();
            foreach (var g in _graphs) g.Destroy();
            _graphs.Clear();
            foreach (var c in _characters) DestroyImmediate(c);
            _characters.Clear();
            foreach (var h in _handles) h.Dispose();
            _handles.Clear();
            _src.Dispose();
            _dst.Dispose();
            _from.Dispose();
        }

        static string Format(Dictionary<(int, int, Mode), double> best, int workers, int[] counts)
        {
            var s = new StringBuilder();
            s.AppendLine($"CPU: {SystemInfo.processorType}, {SystemInfo.processorCount} threads. Job workers: {workers}. " +
                         $"JobsUtility.ThreadIndexCount: {JobsUtility.ThreadIndexCount}. Unity {Application.unityVersion}, " +
                         $"development build: {Debug.isDebugBuild}.");
            foreach (int w in new[] { workers, 0 })
            {
                s.AppendLine();
                s.AppendLine(w == 0 ? "Job workers 0 (all work on the main thread: total CPU ms per frame)"
                                    : $"Job workers {w} (wall ms per frame)");
                s.AppendLine();
                s.AppendLine("| characters | empty | Mecanim only | A, no native call | **A per character** | B, no native call | **B batched** | **Mode B** |");
                s.AppendLine("|---|---|---|---|---|---|---|---|");
                foreach (int n in counts)
                {
                    s.Append($"| {n} | {best[(w, counts[0], Mode.Idle)]:F3}");
                    foreach (var m in new[] { Mode.Mecanim, Mode.ANoCall, Mode.A, Mode.BNoCall, Mode.B, Mode.C })
                        s.Append($" | {best[(w, n, m)]:F3}");
                    s.AppendLine(" |");
                }
                s.AppendLine();
                s.AppendLine("| characters | A − B (µs per character) | A hop: A − A without call (µs per character) | B hop: B − B without call (µs per character) |");
                s.AppendLine("|---|---|---|---|");
                foreach (int n in counts)
                    s.AppendLine($"| {n} | {(best[(w, n, Mode.A)] - best[(w, n, Mode.B)]) * 1000.0 / n:F2} " +
                                 $"| {(best[(w, n, Mode.A)] - best[(w, n, Mode.ANoCall)]) * 1000.0 / n:F2} " +
                                 $"| {(best[(w, n, Mode.B)] - best[(w, n, Mode.BNoCall)]) * 1000.0 / n:F2} |");
            }
            return s.ToString();
        }
    }
}
