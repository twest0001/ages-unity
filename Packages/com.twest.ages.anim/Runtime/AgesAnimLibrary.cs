// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Anim
{
    /// <summary>The ages_anim library: its handle and the function table Burst jobs read.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class AgesAnimLibrary
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesAnimApi>> Slot = SharedStatic<ApiSlot<AgesAnimApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesAnimApi> s_Handle;

        /// <summary>The loaded library (opens or re-attaches on first use).</summary>
        public static SystemHandle<AgesAnimApi> Handle
        {
            get
            {
                s_Handle ??= new SystemHandle<AgesAnimApi>(AgesAnimH.AGES_ANIM_SYSTEM_NAME, "com.twest.ages.anim",
                    AgesAnimH.AGES_ANIM_API_MAJOR, Slot);
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }
    }
}
