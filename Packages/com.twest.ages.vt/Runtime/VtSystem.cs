// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Vt
{
    /// <summary>What Burst jobs read to call ages_vt.</summary>
    public static class VtShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesVtApi>> Slot = SharedStatic<ApiSlot<AgesVtApi>>.GetOrCreate<Key>();
    }

    /// <summary>One loaded vt library: its function table and context.</summary>
    public unsafe struct VtBackend
    {
        public AgesVtApi api;
        public void* ctx;
        public uint generation;
        /// <summary>SystemHandle.Epoch when this copy was taken; 0 for a backend the loader does not manage.</summary>
        public int epoch;
        /// <summary>False once a hot swap or close replaced the table and context: take a new backend.</summary>
        public bool IsCurrent => epoch != 0 && VtSystem.Handle.IsCurrent(epoch);
    }

    /// <summary>The "vt" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class VtSystem
    {
        public const string Name = "vt";
        public const string Package = "com.twest.ages.vt";

        static SystemHandle<AgesVtApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;
        static string s_Error;

        public static SystemHandle<AgesVtApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesVtApi>(Name, Package, AgesVtH.AGES_VT_API_MAJOR, VtShared.Slot);
                    s_Handle.Closed += () => s_CheckedGeneration = 0;
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

        /// <summary>
        /// The library, opened on first use. False when it cannot be loaded or its GPU
        /// constant layout differs from the one these shaders were written for.
        /// </summary>
        public static bool TryGetBackend(out VtBackend backend)
        {
            backend = default;
            try
            {
                var handle = Handle;
                handle.Open();
                if (handle.Generation != s_CheckedGeneration)
                {
                    long layout = 0;
                    var desc = handle.Desc;
                    fixed (byte* key = AgesCore.Utf8("gpu_layout"))
                        AgesCore.Check(desc->query(handle.Context, key, &layout), "query(gpu_layout)");
                    s_CheckedGeneration = handle.Generation;
                    s_LayoutOk = layout == sizeof(AgesVtGpuTexture);
                    s_Error = s_LayoutOk ? null
                        : $"ages_vt uses a {layout}-byte constant block, these shaders were built for {sizeof(AgesVtGpuTexture)}. Update the package and the library together.";
                    if (!s_LayoutOk) Debug.LogError("[ages:vt] " + s_Error);
                }
                if (!s_LayoutOk) return false;
                backend = new VtBackend { api = handle.Api, ctx = handle.Context, generation = handle.Generation, epoch = handle.Epoch };
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:vt] cannot use the vt library: {e.Message}");
                }
                return false;
            }
        }
    }
}
