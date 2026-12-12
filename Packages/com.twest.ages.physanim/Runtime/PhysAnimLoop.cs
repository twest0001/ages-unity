// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Profiling;
using UnityEngine;
using UnityEngine.LowLevel;
using UnityEngine.PlayerLoop;

namespace Ages.PhysAnim
{
    /// <summary>
    /// physanim's place in Unity's frame: the animated pose is restored before
    /// Update (so the Animator starts from it), and everything else runs after
    /// LateUpdate, when the animation is final.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class PhysAnimLoop
    {
        struct AgesPhysAnimRestore { }
        struct AgesPhysAnimStep { }

        static readonly List<AgesRagdoll> s_Ragdolls = new List<AgesRagdoll>();
        static readonly List<AgesRagdoll> s_Batch = new List<AgesRagdoll>();
        static NativeArray<AgesPhysanimPreItem> s_Pre;
        static NativeArray<AgesPhysanimPostItem> s_Post;
        static readonly ProfilerMarker s_Marker = new ProfilerMarker("AGES PhysAnim");

        public static IReadOnlyList<AgesRagdoll> Ragdolls => s_Ragdolls;

        internal static void Add(AgesRagdoll ragdoll)
        {
            if (!s_Ragdolls.Contains(ragdoll)) s_Ragdolls.Add(ragdoll);
        }

        internal static void Remove(AgesRagdoll ragdoll)
        {
            s_Ragdolls.Remove(ragdoll);
            if (s_Ragdolls.Count == 0) Release();
        }

        static void Release()
        {
            if (s_Pre.IsCreated) s_Pre.Dispose();
            if (s_Post.IsCreated) s_Post.Dispose();
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        public static void Install()
        {
            var loop = PlayerLoop.GetCurrentPlayerLoop();
            bool changed = Insert(ref loop, typeof(Update), typeof(Update.ScriptRunBehaviourUpdate), false,
                                  new PlayerLoopSystem { type = typeof(AgesPhysAnimRestore), updateDelegate = Restore });
            changed |= Insert(ref loop, typeof(PreLateUpdate), typeof(PreLateUpdate.ScriptRunBehaviourLateUpdate), true,
                              new PlayerLoopSystem { type = typeof(AgesPhysAnimStep), updateDelegate = Step });
            if (changed) PlayerLoop.SetPlayerLoop(loop);
        }

        static bool Insert(ref PlayerLoopSystem loop, System.Type phaseType, System.Type anchor, bool after, PlayerLoopSystem system)
        {
            for (int i = 0; i < loop.subSystemList.Length; i++)
            {
                ref var phase = ref loop.subSystemList[i];
                if (phase.type != phaseType) continue;
                var list = new List<PlayerLoopSystem>(phase.subSystemList);
                if (list.Exists(s => s.type == system.type)) return false;
                int at = list.FindIndex(s => s.type == anchor);
                list.Insert(at < 0 ? list.Count : at + (after ? 1 : 0), system);
                phase.subSystemList = list.ToArray();
                return true;
            }
            return false;
        }

        [BurstCompile]
        struct PreJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public AgesPhysanimPreItem* items;

            public void Execute(int i)
            {
                ref var slot = ref PhysAnimShared.Slot.Data;
                slot.api.pre_range(slot.ctx, items, (uint)i, (uint)i + 1);
            }
        }

        [BurstCompile]
        struct PostJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public AgesPhysanimPostItem* items;

            public void Execute(int i)
            {
                ref var slot = ref PhysAnimShared.Slot.Data;
                slot.api.post_range(slot.ctx, items, (uint)i, (uint)i + 1);
            }
        }

        static void Restore()
        {
            if (!Application.isPlaying) return;
            for (int i = 0; i < s_Ragdolls.Count; i++) s_Ragdolls[i].RestorePose();
        }

        static void Step()
        {
            if (!Application.isPlaying || s_Ragdolls.Count == 0) return;
            using var scope = s_Marker.Auto();
            Reserve(ref s_Pre, s_Ragdolls.Count);
            Reserve(ref s_Post, s_Ragdolls.Count);

            s_Batch.Clear();
            for (int i = 0; i < s_Ragdolls.Count; i++)
                if (s_Ragdolls[i].Begin(out var item))
                {
                    s_Pre[s_Batch.Count] = item;
                    s_Batch.Add(s_Ragdolls[i]);
                }
            if (s_Batch.Count > 0)
            {
                new PreJob { items = (AgesPhysanimPreItem*)s_Pre.GetUnsafePtr() }.Schedule(s_Batch.Count, 1).Complete();
                for (int i = 0; i < s_Batch.Count; i++) s_Batch[i].Apply(s_Pre[i]);
            }

            s_Batch.Clear();
            for (int i = 0; i < s_Ragdolls.Count; i++)
                if (s_Ragdolls[i].IsActive)
                {
                    s_Post[s_Batch.Count] = s_Ragdolls[i].PostItem();
                    s_Batch.Add(s_Ragdolls[i]);
                }
            if (s_Batch.Count == 0) return;
            new PostJob { items = (AgesPhysanimPostItem*)s_Post.GetUnsafePtr() }.Schedule(s_Batch.Count, 1).Complete();
            for (int i = 0; i < s_Batch.Count; i++) s_Batch[i].WriteBack(s_Post[i].result);
        }

        static void Reserve<T>(ref NativeArray<T> array, int length) where T : unmanaged
        {
            if (array.IsCreated && array.Length >= length) return;
            if (array.IsCreated) array.Dispose();
            array = new NativeArray<T>(Mathf.NextPowerOfTwo(Mathf.Max(length, 4)), Allocator.Persistent);
        }
    }
}
