// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Cine
{
    /// <summary>What Burst jobs read to call ages_cine.</summary>
    public static class CineShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesCineApi>> Slot =
            SharedStatic<ApiSlot<AgesCineApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "cine" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class CineSystem
    {
        public const string Name = "cine";
        public const string Package = "com.twest.ages.cine";

        static SystemHandle<AgesCineApi> s_Handle;

        public static SystemHandle<AgesCineApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesCineApi>(Name, Package, AgesCineH.AGES_CINE_API_MAJOR,
                                                                  CineShared.Slot));

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Open on first use. False (with a log) when the library cannot be loaded.</summary>
        public static bool TryOpen()
        {
            try
            {
                Handle.Open();
                return true;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                return false;
            }
        }
    }
}
