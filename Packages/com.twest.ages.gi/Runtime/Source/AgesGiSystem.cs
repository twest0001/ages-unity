// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>What Burst jobs read to call ages_gi.</summary>
    public static class GiShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesGiApi>> Slot = SharedStatic<ApiSlot<AgesGiApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "gi" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class GiSystem
    {
        public const string Name = "gi";
        public const string Package = "com.twest.ages.gi";

        static SystemHandle<AgesGiApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;
        static string s_Error;

        public static SystemHandle<AgesGiApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesGiApi>(Name, Package, AgesGiH.AGES_GI_API_MAJOR, GiShared.Slot);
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
        /// Opens the library on first use. False (with <see cref="Error"/> set and logged
        /// once) when it cannot be loaded or its GPU record layout differs from the shaders'.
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
                    s_LayoutOk = layout == sizeof(AgesGiGpuCard);
                    s_Error = s_LayoutOk ? null
                        : $"ages_gi uses {layout}-byte card records, these shaders were built for {sizeof(AgesGiGpuCard)}. Update the package and the library together.";
                    if (!s_LayoutOk) Debug.LogError("[ages:gi] " + s_Error);
                }
                return s_LayoutOk;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:gi] cannot use the gi library: {e.Message}");
                }
                return false;
            }
        }

        /// <summary>The library's own default view settings.</summary>
        public static bool TryDefaultSettings(out AgesGiSettings settings)
        {
            settings = new AgesGiSettings { size = (uint)sizeof(AgesGiSettings), version = AgesGiH.AGES_GI_SETTINGS_VERSION };
            if (!TryOpen()) return false;
            fixed (AgesGiSettings* p = &settings)
                AgesCore.Check(Handle.Api.default_settings(Handle.Context, p), "default_settings");
            return true;
        }
    }
}
