// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>What Burst jobs read to call ages_water.</summary>
    public static class WaterShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesWaterApi>> Slot = SharedStatic<ApiSlot<AgesWaterApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "water" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class WaterSystem
    {
        public const string Name = "water";
        public const string Package = "com.twest.ages.water";

        static SystemHandle<AgesWaterApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesWaterApi> Handle =>
            s_Handle ??= new SystemHandle<AgesWaterApi>(Name, Package, AgesWaterH.AGES_WATER_API_MAJOR, WaterShared.Slot);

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

        /// <summary>Opens the library on first use; false (logged once) when it cannot be loaded.</summary>
        public static bool TryOpen()
        {
            try
            {
                Handle.Open();
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message) Debug.LogError($"[ages:water] cannot use the water library: {e.Message}");
                s_Error = e.Message;
                return false;
            }
        }

        internal static AgesVec3 V(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        internal static Vector3 V(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        internal static AgesQuat Q(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
    }
}
