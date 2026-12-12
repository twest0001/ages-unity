// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using UnityEngine;

namespace Ages.Ephem
{
    public static class EphemShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesEphemApi>> Slot =
            SharedStatic<ApiSlot<AgesEphemApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "ephem" native library.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class EphemSystem
    {
        public const string Name = "ephem";
        public const string Package = "com.twest.ages.ephem";

        static SystemHandle<AgesEphemApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesEphemApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesEphemApi>(Name, Package, AgesEphemH.AGES_EPHEM_API_MAJOR,
                                                                  EphemShared.Slot));

        /// <summary>Why the library could not be used, or null.</summary>
        public static string Error => s_Error;

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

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
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:ephem] cannot use the ephem library: {e.Message}");
                }
                return false;
            }
        }

        /// <summary>Sunrise, solar noon and sunset for a profile's place on a date.</summary>
        public static bool TrySunEvents(AgesDayProfile profile, int year, int month, int day,
                                        out AgesEphemEvents events)
        {
            events = new AgesEphemEvents { size = (uint)sizeof(AgesEphemEvents), version = 1 };
            if (profile == null || !TryOpen()) return false;
            var date = new AgesEphemDate { year = year, month = month, day = day };
            var observer = profile.ToObserver();
            var dst = profile.ToDst();
            fixed (AgesEphemEvents* e = &events)
                return Handle.Api.sun_events(Handle.Context, &date, &observer, &dst, e) >= 0;
        }
    }
}
