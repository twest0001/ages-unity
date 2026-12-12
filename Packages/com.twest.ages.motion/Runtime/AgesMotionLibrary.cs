// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Unity.Burst;

namespace Ages.Motion
{
    /// <summary>The ages_motion library: its handle and the function table Burst jobs read.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class AgesMotionLibrary
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesMotionApi>> Slot = SharedStatic<ApiSlot<AgesMotionApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesMotionApi> s_Handle;

        public static SystemHandle<AgesMotionApi> Handle
        {
            get
            {
                s_Handle ??= new SystemHandle<AgesMotionApi>(AgesMotionH.AGES_MOTION_SYSTEM_NAME, "com.twest.ages.motion",
                    AgesMotionH.AGES_MOTION_API_MAJOR, Slot);
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }
    }
}
