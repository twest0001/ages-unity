// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using System.Threading;
using Unity.Burst;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Jobs.LowLevel.Unsafe;
using UnityEngine;

namespace Ages
{
    /// <summary>
    /// The host's parallel_for (ages_abi.h) on the Unity job system. Called on the
    /// main thread it schedules one job per range and completes it. Called from
    /// inside a job, from another thread, or from inside another range it runs
    /// every range on the calling thread, since a job must never wait on jobs.
    ///
    /// The loader outlives the scripting domain, so the callbacks are registered
    /// after every script reload and removed before it.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    static unsafe class HostParallel
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate void ParallelForFn(void* user, uint count, uint grain, IntPtr fn, void* fnUser);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate uint WorkerCountFn(void* user);

        // The delegates must stay alive as long as the loader holds their pointers.
        static readonly ParallelForFn s_ParallelFor = ParallelFor;
        static readonly WorkerCountFn s_WorkerCount = WorkerCount;
        static int s_MainThread;
        static uint s_Workers;
        [ThreadStatic] static int t_Depth;

        [BurstCompile]
        struct RangeJob : IJobParallelFor
        {
            [NativeDisableUnsafePtrRestriction] public IntPtr Fn;
            [NativeDisableUnsafePtrRestriction] public IntPtr User;
            public uint Count, Grain;
            [NativeSetThreadIndex] int _thread;

            public void Execute(int range)
            {
                uint begin = (uint)range * Grain;
                uint end = Count - begin > Grain ? begin + Grain : Count;
                ((delegate* unmanaged[Cdecl]<void*, uint, uint, uint, void>)Fn)((void*)User, begin, end, (uint)_thread);
            }
        }

        /// <summary>Offers the fan-out to the loader. Main thread, after ages_loader_init.</summary>
        public static void Register()
        {
            s_MainThread = Thread.CurrentThread.ManagedThreadId;
            s_Workers = (uint)JobsUtility.ThreadIndexCount;
            var parallel = new AgesLoaderParallel
            {
                size = (uint)sizeof(AgesLoaderParallel),
                version = AgesLoaderH.AGES_LOADER_PARALLEL_VERSION,
                parallel_for = (delegate* unmanaged[Cdecl]<void*, uint, uint, delegate* unmanaged[Cdecl]<void*, uint, uint, uint, void>, void*, void>)
                    Marshal.GetFunctionPointerForDelegate(s_ParallelFor),
                worker_count = (delegate* unmanaged[Cdecl]<void*, uint>)Marshal.GetFunctionPointerForDelegate(s_WorkerCount),
                flags = AgesAbiH.AGES_HOST_FLAG_FRAME_PARALLEL,
            };
            AgesCore.Check(AgesLoaderNative.ages_loader_set_parallel(&parallel), "ages_loader_set_parallel");
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= Unregister;
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Unregister;
#endif
        }

#if UNITY_EDITOR
        static void Unregister() => AgesLoaderNative.ages_loader_set_parallel(null);
#endif

        [AOT.MonoPInvokeCallback(typeof(WorkerCountFn))]
        static uint WorkerCount(void* user) => s_Workers;

        [AOT.MonoPInvokeCallback(typeof(ParallelForFn))]
        static void ParallelFor(void* user, uint count, uint grain, IntPtr fn, void* fnUser)
        {
            if (fn == IntPtr.Zero || count == 0) return;
            try // never let an exception cross into native code
            {
                if (grain == 0) grain = Math.Max(1u, count / (s_Workers * 4));
                int ranges = (int)((count - 1) / grain + 1);
                bool serial = ranges == 1 || t_Depth > 0 || Thread.CurrentThread.ManagedThreadId != s_MainThread
                              || JobsUtility.IsExecutingJob;
                if (!serial)
                {
                    new RangeJob { Fn = fn, User = (IntPtr)fnUser, Count = count, Grain = grain }.Schedule(ranges, 1).Complete();
                    return;
                }
                var range = (delegate* unmanaged[Cdecl]<void*, uint, uint, uint, void>)fn;
                uint worker = (uint)JobsUtility.ThreadIndex;
                t_Depth++;
                try
                {
                    for (uint begin = 0; begin < count;)
                    {
                        uint end = count - begin > grain ? begin + grain : count;
                        range(fnUser, begin, end, worker);
                        begin = end;
                    }
                }
                finally { t_Depth--; }
            }
            catch (Exception e) { Debug.LogException(e); }
        }
    }
}
