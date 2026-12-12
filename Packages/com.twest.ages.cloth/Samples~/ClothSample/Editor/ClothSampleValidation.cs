// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using Ages.Cloth.EditorTools;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Profiling;
using Debug = UnityEngine.Debug;

namespace Ages.Cloth.Samples
{
    /// <summary>
    /// Drives the sample scenes headless with their own scheduler. Called by
    /// Ages.Cloth.Editor.ClothValidation.RunAll when the sample is imported into Assets.
    /// </summary>
    public static class ClothSampleValidation
    {
        const int Frames = 600;
        const float Dt = 1f / 60f;

        struct Run
        {
            public bool Ok;
            public string Problem;
            public ulong Hash;
            public double StepMs, FinishMs;
            public int AllocationsAfterWarmUp;
            public List<AgesClothAsset> Assets;
        }

        public static bool RunAll()
        {
            bool ok = true;
            var simulation = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
            try
            {
                foreach (ClothSampleKind kind in Enum.GetValues(typeof(ClothSampleKind)))
                {
                    if (kind == ClothSampleKind.HotSwap) continue; // checked against the cape below
                    var run = Simulate(kind, ClothSchedule.Jobs, -1);
                    ok &= Report("sample." + kind, run.Ok, run.Problem);
                    if (kind == ClothSampleKind.CrowdOfCapes)
                    {
                        Debug.Log($"  crowd of 32: main thread {run.StepMs:0.000} ms to start a frame, {run.FinishMs:0.000} ms to finish it");
                        ok &= Report("sample.crowd.no_gc", run.AllocationsAfterWarmUp == 0,
                            run.AllocationsAfterWarmUp + " GC allocations after warm-up");
                    }
                }
                var first = Simulate(ClothSampleKind.CapeRun, ClothSchedule.Jobs, -1);
                var second = Simulate(ClothSampleKind.CapeRun, ClothSchedule.Jobs, -1);
                ok &= Report("determinism.repeat", first.Ok && second.Ok && first.Hash == second.Hash,
                    $"{first.Hash:x16} != {second.Hash:x16}");
                var step = Simulate(ClothSampleKind.CapeRun, ClothSchedule.Step, -1);
                ok &= Report("determinism.step_vs_jobs", step.Ok && step.Hash == first.Hash, $"{step.Hash:x16} != {first.Hash:x16}");
                var swap = Simulate(ClothSampleKind.HotSwap, ClothSchedule.Jobs, Frames / 2);
                ok &= Report("determinism.hot_swap", swap.Ok && swap.Hash == first.Hash,
                    swap.Ok ? $"{swap.Hash:x16} != {first.Hash:x16}" : swap.Problem);
            }
            finally { Physics.simulationMode = simulation; }
            return ok;
        }

        static bool Report(string name, bool ok, string problem)
        {
            Debug.Log(ok ? "AGES-PASS cloth." + name : $"AGES-FAIL cloth.{name}: {problem}");
            return ok;
        }

        static Run Simulate(ClothSampleKind kind, ClothSchedule schedule, int swapAt)
        {
            var run = new Run { Ok = true };
            var scheduler = new ClothScheduler { schedule = schedule };
            ClothSample sample = null;
            var allocations = Recorder.Get("GC.Alloc");
            try
            {
                sample = ClothSampleBuilder.Build(kind);
                var cloths = sample.Cloths;
                var issues = new HashSet<AgesClothAsset>();
                foreach (var cloth in cloths)
                    if (issues.Add(cloth.asset) &&
                        AgesClothValidator.Check(cloth.asset).Exists(i => i.Severity == AgesSeverity.Error))
                        return Fail(run, "its cloth asset does not validate");
                foreach (var cloth in cloths) scheduler.Add(cloth);

                var watch = new Stopwatch();
                for (int frame = 0; frame < Frames; frame++)
                {
                    sample.Animate(frame * Dt);
                    if (kind == ClothSampleKind.CurtainAndSpheres) Physics.Simulate(Dt);
                    Physics.SyncTransforms();
                    if (frame == swapAt)
                    {
                        scheduler.Finish();
                        var record = HotSwap.Swap(ClothSystem.Name);
                        if (record == null || !record.Succeeded) return Fail(run, "the hot swap did not happen");
                    }
                    bool measure = kind == ClothSampleKind.CrowdOfCapes && frame >= 60;
                    if (measure)
                    {
                        allocations.enabled = false;
                        allocations.FilterToCurrentThread();
                        allocations.enabled = true;
                    }
                    scheduler.Tick(Dt, frame * Dt);
                    scheduler.Finish();
                    if (measure)
                    {
                        allocations.enabled = false;
                        allocations.CollectFromAllThreads();
                        run.AllocationsAfterWarmUp += allocations.sampleBlockCount;
                    }
                    run.StepMs += scheduler.TickMilliseconds;
                    run.FinishMs += scheduler.FinishMilliseconds;

                    foreach (var cloth in cloths)
                    {
                        if (!cloth.IsSimulating) return Fail(run, "no instance: " + cloth.Error);
                        var b = cloth.WorldBounds;
                        if (!Finite(b.min) || !Finite(b.max)) return Fail(run, "NaN bounds at frame " + frame);
                        if (!sample.Expected.Contains(b.min) || !sample.Expected.Contains(b.max))
                            return Fail(run, $"cloth left the expected box at frame {frame}: {b.min} .. {b.max}");
                    }
                }
                run.StepMs /= Frames;
                run.FinishMs /= Frames;
                run.Hash = Hash(cloths);
                if (run.Hash == 0) return Fail(run, "NaN or unreadable particles");
                return run;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                return Fail(run, e.Message);
            }
            finally
            {
                scheduler.Dispose();
                sample?.Dispose();
            }
        }

        static Run Fail(Run run, string problem)
        {
            run.Ok = false;
            run.Problem = problem;
            return run;
        }

        static bool Finite(Vector3 v) =>
            !float.IsNaN(v.x + v.y + v.z) && !float.IsInfinity(v.x + v.y + v.z);

        /// <summary>FNV-1a over every particle position; 0 if any is not finite or cannot be read.</summary>
        static unsafe ulong Hash(List<AgesCloth> cloths)
        {
            var system = ClothSystem.Handle;
            ulong h = 14695981039346656037UL;
            foreach (var cloth in cloths)
            {
                uint count = 0;
                var instance = new AgesClothInstanceInfo
                {
                    size = (uint)sizeof(AgesClothInstanceInfo), version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                };
                if (system.Api.instance_info(system.Context, cloth.Instance, &instance) < 0) return 0;
                using (var positions = new NativeArray<AgesVec3>((int)instance.particle_count, Allocator.Temp))
                {
                    var view = new AgesView
                    {
                        data = positions.GetUnsafePtr(), count = (ulong)positions.Length, stride = (uint)sizeof(AgesVec3),
                    };
                    if (system.Api.instance_read_particles(system.Context, cloth.Instance, AgesClothH.AGES_CLOTH_SPACE_WORLD,
                            &view, null, &count) < 0)
                        return 0;
                    var bytes = (byte*)positions.GetUnsafeReadOnlyPtr();
                    for (int i = 0; i < (int)count * sizeof(AgesVec3); i++) h = unchecked((h ^ bytes[i]) * 1099511628211UL);
                    for (int i = 0; i < (int)count; i++)
                        if (!Finite(new Vector3(positions[i].x, positions[i].y, positions[i].z)))
                            return 0;
                }
            }
            return h;
        }
    }
}
