// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Jobs;

namespace Ages.IK
{
    /// <summary>Timings of the last batch, in milliseconds.</summary>
    public struct IkStats
    {
        public int characters, bones, goals;
        public double gatherMs, jobsMs, applyMs, totalMs;
    }

    /// <summary>
    /// Solves every <see cref="AgesIkCharacter"/> in one batch after the animation: the main thread gathers goals, jobs read
    /// the bones, the library solves characters in parallel, jobs write the bones back.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesIkRunner
    {
        static readonly List<AgesIkCharacter> s_Characters = new List<AgesIkCharacter>();
        static bool s_Dirty = true;
        static GameObject s_Host;

        static TransformAccessArray s_Bones;
        static NativeArray<int> s_BoneCharacter;
        static NativeArray<float3> s_Pos;
        static NativeArray<quaternion> s_Rot;
        static NativeArray<AgesTransform> s_Model;
        static NativeArray<byte> s_Active;
        static NativeArray<float3> s_RootPos;
        static NativeArray<quaternion> s_RootRot;
        static NativeArray<AgesIkxCharacter> s_Handles;
        static NativeArray<uint> s_PoseOffsets, s_GoalOffsets, s_GoalCounts;
        static NativeList<AgesIkxGoal> s_Goals;
        static NativeArray<AgesIkxResult> s_Results;
        static AgesIkxFrame* s_Frame;
        static int[] s_BoneStart = new int[0];

        public static IkStats Stats;
        public static int CharacterCount => s_Characters.Count;
        public static IReadOnlyList<AgesIkCharacter> Characters => s_Characters;

        /// <summary>Set to false to run the batch yourself with <see cref="Run"/>.</summary>
        public static bool AutoRun = true;

        internal static void Add(AgesIkCharacter c)
        {
            if (!s_Characters.Contains(c)) s_Characters.Add(c);
            s_Dirty = true;
            EnsureHost();
        }

        internal static void Remove(AgesIkCharacter c)
        {
            s_Characters.Remove(c);
            s_Dirty = true;
        }

        internal static void MarkDirty() => s_Dirty = true;

        static void EnsureHost()
        {
            if (s_Host != null || !Application.isPlaying) return;
            s_Host = new GameObject("AGES IK Runner") { hideFlags = HideFlags.HideAndDontSave };
            Object.DontDestroyOnLoad(s_Host);
            s_Host.AddComponent<IkRunnerBehaviour>();
        }

        [DefaultExecutionOrder(32000)]
        sealed class IkRunnerBehaviour : MonoBehaviour
        {
            void LateUpdate() { if (AutoRun) Run(Time.deltaTime); }
        }

        /// <summary>Gathers, solves and applies the IK of every character now.</summary>
        public static void Run(float dt)
        {
            var total = Stopwatch.StartNew();
            Stats = default;
            if (s_Characters.Count == 0) return;
            if (s_Dirty) Rebuild();
            var handle = IkSystem.Open();
            int n = s_Characters.Count;

            var gather = Stopwatch.StartNew();
            s_Goals.Clear();
            int active = 0, goalTotal = 0;
            var goalStart = new int[n];
            var goalCount = new int[n];
            for (int i = 0; i < n; i++)
            {
                var c = s_Characters[i];
                s_Active[i] = 0;
                if (c == null || c.Rig == null || !c.Rig.IsAlive || !c.isActiveAndEnabled) continue;
                goalStart[i] = s_Goals.Length;
                int count = c.CollectGoals(s_Goals, dt);
                goalCount[i] = count;
                if (count == 0) continue;
                s_Active[i] = 1;
                active++;
                goalTotal += count;
                var root = c.Root;
                s_RootPos[i] = root.position;
                s_RootRot[i] = root.rotation;
            }
            Stats.gatherMs = gather.Elapsed.TotalMilliseconds;
            Stats.characters = active;
            Stats.goals = goalTotal;
            if (active == 0) { Stats.totalMs = total.Elapsed.TotalMilliseconds; return; }

            for (int i = 0; i < n; i++)
            {
                s_GoalOffsets[i] = (uint)goalStart[i];
                s_GoalCounts[i] = (uint)goalCount[i];
            }
            if (!s_Results.IsCreated || s_Results.Length < s_Goals.Length)
            {
                if (s_Results.IsCreated) s_Results.Dispose();
                s_Results = new NativeArray<AgesIkxResult>(math.max(64, s_Goals.Length * 2), Allocator.Persistent);
            }
            *s_Frame = new AgesIkxFrame
            {
                size = (uint)sizeof(AgesIkxFrame),
                version = AgesIkH.AGES_IKX_FRAME_VERSION,
                delta_time = dt,
                characters = (AgesIkxCharacter*)s_Handles.GetUnsafePtr(),
                count = (ulong)n,
                poses = (AgesTransform*)s_Model.GetUnsafePtr(),
                pose_offsets = (uint*)s_PoseOffsets.GetUnsafePtr(),
                goals = s_Goals.GetUnsafePtr(),
                goal_offsets = (uint*)s_GoalOffsets.GetUnsafePtr(),
                goal_counts = (uint*)s_GoalCounts.GetUnsafePtr(),
                results = (AgesIkxResult*)s_Results.GetUnsafePtr(),
            };

            var jobs = Stopwatch.StartNew();
            int bones = s_BoneCharacter.Length;
            var read = new ReadBonesJob { active = s_Active, boneCharacter = s_BoneCharacter, pos = s_Pos, rot = s_Rot }
                .ScheduleReadOnly(s_Bones, 16);
            var toModel = new ToModelJob
            {
                active = s_Active, boneCharacter = s_BoneCharacter, rootPos = s_RootPos, rootRot = s_RootRot,
                pos = s_Pos, rot = s_Rot, model = s_Model,
            }.Schedule(bones, 64, read);
            int batches = math.max(1, math.min(n, JobsUtility.JobWorkerCount + 1));
            var solve = new SolveJob { frame = s_Frame, items = n, batches = batches }.Schedule(batches, 1, toModel);
            handle.AddDependency(solve);
            var toWorld = new ToWorldJob
            {
                active = s_Active, boneCharacter = s_BoneCharacter, rootPos = s_RootPos, rootRot = s_RootRot,
                pos = s_Pos, rot = s_Rot, model = s_Model,
            }.Schedule(bones, 64, solve);
            var write = new WriteBonesJob { active = s_Active, boneCharacter = s_BoneCharacter, pos = s_Pos, rot = s_Rot }
                .Schedule(s_Bones, toWorld);
            write.Complete();
            Stats.jobsMs = jobs.Elapsed.TotalMilliseconds;

            var apply = Stopwatch.StartNew();
            for (int i = 0; i < n; i++)
                if (s_Active[i] != 0) s_Characters[i].StoreResults((AgesIkxResult*)s_Results.GetUnsafePtr() + goalStart[i], goalCount[i]);
            Stats.applyMs = apply.Elapsed.TotalMilliseconds;
            Stats.bones = bones;
            Stats.totalMs = total.Elapsed.TotalMilliseconds;
        }

        static void Rebuild()
        {
            s_Dirty = false;
            s_Characters.RemoveAll(c => c == null);
            Free();
            int n = s_Characters.Count;
            if (n == 0) return;
            int bones = 0;
            foreach (var c in s_Characters) bones += c.Rig != null ? c.Rig.Bones.Length : 0;
            var transforms = new Transform[bones];
            var owner = new int[bones];
            s_BoneStart = new int[n];
            s_PoseOffsets = new NativeArray<uint>(n, Allocator.Persistent);
            s_GoalOffsets = new NativeArray<uint>(n, Allocator.Persistent);
            s_GoalCounts = new NativeArray<uint>(n, Allocator.Persistent);
            s_Handles = new NativeArray<AgesIkxCharacter>(n, Allocator.Persistent);
            s_Active = new NativeArray<byte>(n, Allocator.Persistent);
            s_RootPos = new NativeArray<float3>(n, Allocator.Persistent);
            s_RootRot = new NativeArray<quaternion>(n, Allocator.Persistent);
            int at = 0;
            for (int i = 0; i < n; i++)
            {
                var rig = s_Characters[i].Rig;
                s_BoneStart[i] = at;
                s_PoseOffsets[i] = (uint)at;
                s_Handles[i] = rig != null ? rig.Handle : default;
                if (rig == null) continue;
                for (int b = 0; b < rig.Bones.Length; b++) { transforms[at] = rig.Bones[b]; owner[at] = i; at++; }
            }
            s_BoneCharacter = new NativeArray<int>(owner, Allocator.Persistent);
            s_Pos = new NativeArray<float3>(bones, Allocator.Persistent);
            s_Rot = new NativeArray<quaternion>(bones, Allocator.Persistent);
            s_Model = new NativeArray<AgesTransform>(bones, Allocator.Persistent);
            s_Bones = new TransformAccessArray(transforms);
            s_Goals = new NativeList<AgesIkxGoal>(n * 8, Allocator.Persistent);
            s_Frame = (AgesIkxFrame*)UnsafeUtility.Malloc(sizeof(AgesIkxFrame), 16, Allocator.Persistent);
        }

        static void Free()
        {
            if (s_Bones.isCreated) s_Bones.Dispose();
            foreach (var d in new System.Action[]
            {
                () => Dispose(ref s_BoneCharacter), () => Dispose(ref s_Pos), () => Dispose(ref s_Rot), () => Dispose(ref s_Model),
                () => Dispose(ref s_Active), () => Dispose(ref s_RootPos), () => Dispose(ref s_RootRot), () => Dispose(ref s_Handles),
                () => Dispose(ref s_PoseOffsets), () => Dispose(ref s_GoalOffsets), () => Dispose(ref s_GoalCounts),
            }) d();
            if (s_Goals.IsCreated) s_Goals.Dispose();
            if (s_Frame != null) UnsafeUtility.Free(s_Frame, Allocator.Persistent);
            s_Frame = null;
        }

        static void Dispose<T>(ref NativeArray<T> a) where T : unmanaged
        {
            if (a.IsCreated) a.Dispose();
        }

        /// <summary>Frees the batch buffers (tests, and before a domain reload).</summary>
        public static void Shutdown()
        {
            Free();
            if (s_Results.IsCreated) s_Results.Dispose();
            s_Characters.Clear();
            s_Dirty = true;
        }

        // ---- jobs ------------------------------------------------------------------------------------------

        [BurstCompile]
        struct ReadBonesJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<byte> active;
            [ReadOnly] public NativeArray<int> boneCharacter;
            [NativeDisableParallelForRestriction] public NativeArray<float3> pos;
            [NativeDisableParallelForRestriction] public NativeArray<quaternion> rot;
            public void Execute(int i, TransformAccess t)
            {
                if (active[boneCharacter[i]] == 0) return;
                pos[i] = t.position;
                rot[i] = t.rotation;
            }
        }

        [BurstCompile]
        struct ToModelJob : IJobParallelFor
        {
            [ReadOnly] public NativeArray<byte> active;
            [ReadOnly] public NativeArray<int> boneCharacter;
            [ReadOnly] public NativeArray<float3> rootPos;
            [ReadOnly] public NativeArray<quaternion> rootRot;
            [ReadOnly] public NativeArray<float3> pos;
            [ReadOnly] public NativeArray<quaternion> rot;
            [NativeDisableParallelForRestriction] public NativeArray<AgesTransform> model;
            public void Execute(int i)
            {
                int c = boneCharacter[i];
                if (active[c] == 0) return;
                var inverse = math.inverse(rootRot[c]);
                float3 p = math.mul(inverse, pos[i] - rootPos[c]);
                quaternion q = math.mul(inverse, rot[i]);
                model[i] = new AgesTransform
                {
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    rot = new AgesQuat { x = q.value.x, y = q.value.y, z = q.value.z, w = q.value.w },
                    scale = new AgesVec3 { x = 1, y = 1, z = 1 },
                };
            }
        }

        [BurstCompile]
        struct SolveJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public AgesIkxFrame* frame;
            public int items, batches;
            public void Execute(int batch)
            {
                uint begin = (uint)((long)items * batch / batches), end = (uint)((long)items * (batch + 1) / batches);
                ref var slot = ref IkShared.Slot.Data;
                slot.api.solve_range(slot.ctx, frame, begin, end, (uint)batch);
            }
        }

        [BurstCompile]
        struct ToWorldJob : IJobParallelFor
        {
            [ReadOnly] public NativeArray<byte> active;
            [ReadOnly] public NativeArray<int> boneCharacter;
            [ReadOnly] public NativeArray<float3> rootPos;
            [ReadOnly] public NativeArray<quaternion> rootRot;
            [ReadOnly] public NativeArray<AgesTransform> model;
            [NativeDisableParallelForRestriction] public NativeArray<float3> pos;
            [NativeDisableParallelForRestriction] public NativeArray<quaternion> rot;
            public void Execute(int i)
            {
                int c = boneCharacter[i];
                if (active[c] == 0) return;
                var m = model[i];
                pos[i] = math.mul(rootRot[c], new float3(m.pos.x, m.pos.y, m.pos.z)) + rootPos[c];
                rot[i] = math.normalize(math.mul(rootRot[c], new quaternion(m.rot.x, m.rot.y, m.rot.z, m.rot.w)));
            }
        }

        [BurstCompile]
        struct WriteBonesJob : IJobParallelForTransform
        {
            [ReadOnly] public NativeArray<byte> active;
            [ReadOnly] public NativeArray<int> boneCharacter;
            [ReadOnly] public NativeArray<float3> pos;
            [ReadOnly] public NativeArray<quaternion> rot;
            public void Execute(int i, TransformAccess t)
            {
                if (active[boneCharacter[i]] == 0) return;
                t.SetPositionAndRotation(pos[i], rot[i]);
            }
        }
    }
}
