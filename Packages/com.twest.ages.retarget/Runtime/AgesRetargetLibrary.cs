// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Unity.Burst;

namespace Ages.Retarget
{
    /// <summary>The ages_retarget library: its handle and the function table Burst jobs read.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class AgesRetargetLibrary
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesRetargetApi>> Slot = SharedStatic<ApiSlot<AgesRetargetApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesRetargetApi> s_Handle;

        public static SystemHandle<AgesRetargetApi> Handle
        {
            get
            {
                s_Handle ??= new SystemHandle<AgesRetargetApi>(AgesRetargetH.AGES_RETARGET_SYSTEM_NAME, "com.twest.ages.retarget",
                    AgesRetargetH.AGES_RETARGET_API_MAJOR, Slot);
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }
    }
}
