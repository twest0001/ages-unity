// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Unity.Burst;

namespace Ages.AnimGraph
{
    /// <summary>The ages_animgraph library: its handle and the function table Burst jobs read.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class AgesAnimGraphLibrary
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesAnimgraphApi>> Slot = SharedStatic<ApiSlot<AgesAnimgraphApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesAnimgraphApi> s_Handle;

        public static SystemHandle<AgesAnimgraphApi> Handle
        {
            get
            {
                s_Handle ??= new SystemHandle<AgesAnimgraphApi>(AgesAnimgraphH.AGES_ANIMGRAPH_SYSTEM_NAME, "com.twest.ages.animgraph",
                    AgesAnimgraphH.AGES_ANIMGRAPH_API_MAJOR, Slot);
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }
    }
}
