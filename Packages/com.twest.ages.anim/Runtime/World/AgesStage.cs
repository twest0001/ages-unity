// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Anim
{
    /// <summary>
    /// One step of the per-frame job chain (DESIGN 5.4). Stages run in Order:
    /// sources write poses, modifiers change them, the world writes transforms.
    /// </summary>
    public interface IAgesStage
    {
        int Order { get; }
        /// <summary>MAIN, before any job of this frame: batch library inputs here.</summary>
        void Prepare(AgesFrame frame);
        /// <summary>MAIN. Schedule this stage's jobs after `dependsOn` and return the new tail.</summary>
        JobHandle Schedule(AgesFrame frame, JobHandle dependsOn);
        /// <summary>MAIN, after every job of the frame completed: events, root motion.</summary>
        void Completed(AgesFrame frame);
    }

    public static class AgesStageOrder
    {
        public const int Players = 100, MotionMatching = 110, Retarget = 200, Warping = 250,
            IK = 300, PoseWarping = 400, Inertialization = 500;
    }

    /// <summary>What a stage sees of the frame.</summary>
    public sealed class AgesFrame
    {
        public AgesAnimationWorld World;
        public float DeltaTime;
        /// <summary>LOCAL poses of every character; character c starts at c.PoseOffset.</summary>
        public NativeArray<AgesTransform> Poses;
        /// <summary>
        /// Poses as a pointer for stage jobs. Jobs already scheduled use the array,
        /// so ordering comes from the dependency chain, not the safety system.
        /// </summary>
        public unsafe AgesTransform* PosePointer =>
            (AgesTransform*)NativeArrayUnsafeUtility.GetUnsafeBufferPointerWithoutChecks(Poses);
        public IReadOnlyList<AgesCharacter> Characters;
    }

    /// <summary>
    /// Splits a RANGE call over batches. A library may only be handed worker
    /// indices below its host's worker_count(), so the batch index is passed as the
    /// worker index and there are never more batches than workers.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesRange
    {
        /// <summary>
        /// worker_count() as the host configured it. The core binding does not set
        /// one yet, so the loader's default of 1 applies: RANGE work runs as one job.
        /// </summary>
        public static int Workers = 1;

        public static int Batches(int items) => items <= 0 ? 0 : System.Math.Min(items, System.Math.Max(1, Workers));

        public static void Slice(int items, int batches, int batch, out uint begin, out uint end)
        {
            begin = (uint)((long)items * batch / batches);
            end = (uint)((long)items * (batch + 1) / batches);
        }
    }
}
