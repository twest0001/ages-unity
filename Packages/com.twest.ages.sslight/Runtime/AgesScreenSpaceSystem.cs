// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.ScreenSpace
{
    /// <summary>The "sslight" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class AgesScreenSpaceSystem
    {
        class Key { }
        static readonly SharedStatic<ApiSlot<AgesSslightApi>> s_Slot =
            SharedStatic<ApiSlot<AgesSslightApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesSslightApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesSslightApi> Handle
        {
            get
            {
                if (s_Handle == null)
                    s_Handle = new SystemHandle<AgesSslightApi>("sslight", "com.twest.ages.sslight",
                                                               AgesSslightH.AGES_SSLIGHT_API_MAJOR, s_Slot);
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Opens the library; false (logged once) when it cannot be used.</summary>
        public static bool TryOpen()
        {
            try
            {
                var handle = Handle;
                handle.Open();
                long layout = 0;
                fixed (byte* key = AgesCore.Utf8("gpu_layout"))
                    AgesCore.Check(handle.Desc->query(handle.Context, key, &layout), "query(gpu_layout)");
                if (layout != sizeof(AgesSslightGpuConstants))
                    throw new InvalidOperationException(
                        $"ages_sslight uses a {layout}-byte constant block, these shaders were built for {sizeof(AgesSslightGpuConstants)}");
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message) Debug.LogError($"[ages:sslight] cannot use the library: {e.Message}");
                s_Error = e.Message;
                return false;
            }
        }
    }
}
