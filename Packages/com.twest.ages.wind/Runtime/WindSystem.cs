// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>What Burst jobs read to call ages_wind.</summary>
    public static class WindShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesWindApi>> Slot = SharedStatic<ApiSlot<AgesWindApi>>.GetOrCreate<Key>();
    }

    /// <summary>One loaded wind library: its function table and context. Take it again after a swap.</summary>
    public unsafe struct WindBackend
    {
        public AgesWindApi api;
        public void* ctx;
        public uint generation;
        /// <summary>SystemHandle.Epoch when this copy was taken; 0 for a backend the loader does not manage.</summary>
        public int epoch;
        /// <summary>False once a hot swap or close replaced the table and context: take a new backend.</summary>
        public bool IsCurrent => epoch != 0 && WindSystem.Handle.IsCurrent(epoch);
    }

    /// <summary>The "wind" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class WindSystem
    {
        public const string Name = "wind";
        public const string Package = "com.twest.ages.wind";

        static SystemHandle<AgesWindApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesWindApi> Handle =>
            s_Handle ??= new SystemHandle<AgesWindApi>(Name, Package, AgesWindH.AGES_WIND_API_MAJOR, WindShared.Slot);

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static bool TryGetBackend(out WindBackend backend)
        {
            backend = default;
            try
            {
                var handle = Handle;
                handle.Open();
                backend = new WindBackend { api = handle.Api, ctx = handle.Context, generation = handle.Generation, epoch = handle.Epoch };
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:wind] cannot use the wind library: {e.Message}");
                }
                return false;
            }
        }

        /// <summary>Logs a failed call once per message; returns whether it succeeded.</summary>
        public static bool Succeeded(int result, string what)
        {
            if (result >= 0) return true;
            Debug.LogError($"[ages:wind] {what}: {AgesCore.ResultName(result)} ({result})");
            return false;
        }
    }
}
