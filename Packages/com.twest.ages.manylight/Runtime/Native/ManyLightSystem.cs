// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The "manylight" system library, opened through the AGES loader.
// Needs Runtime/Generated and Runtime/EpicDerived bindings from
// scripts/gen_bindings.py; define AGES_MANYLIGHT_NATIVE once they exist.
#if AGES_MANYLIGHT_NATIVE
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.ManyLight
{
    /// <summary>What Burst jobs read to call ages_manylight.</summary>
    public static class ManyLightShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesManylightApi>> Slot =
            SharedStatic<ApiSlot<AgesManylightApi>>.GetOrCreate<Key>();
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class ManyLightSystem
    {
        public const string Name = "manylight";
        public const string Package = "com.twest.ages.manylight";

        static SystemHandle<AgesManylightApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error { get; private set; }

        public static SystemHandle<AgesManylightApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesManylightApi>(Name, Package, AgesManylightH.AGES_MANYLIGHT_API_MAJOR,
                                                                 ManyLightShared.Slot);
                    s_Handle.Closed += () => s_CheckedGeneration = 0;
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again. Never opens it.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>
        /// Opens the library on first use. False (with <see cref="Error"/>, logged once)
        /// when it cannot be loaded or its constant block differs from the shaders'.
        /// </summary>
        public static bool TryOpen()
        {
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
                    s_LayoutOk = layout == AgesManyLightGpuConstants.Size;
                    Error = s_LayoutOk ? null
                        : $"ages_manylight uses a {layout}-byte constant block, these shaders expect {AgesManyLightGpuConstants.Size}.";
                    if (!s_LayoutOk) Debug.LogError("[ages:manylight] " + Error);
                }
                return s_LayoutOk;
            }
            catch (Exception e)
            {
                if (Error != e.Message)
                {
                    Error = e.Message;
                    Debug.LogWarning($"[ages:manylight] cannot use the native library: {e.Message}");
                }
                return false;
            }
        }
    }
}
#endif
