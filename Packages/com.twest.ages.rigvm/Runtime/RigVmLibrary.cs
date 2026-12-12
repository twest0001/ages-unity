// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Unity.Burst;

namespace Ages.Rigvm
{
    /// <summary>The ages_rigvm library: its handle and the function table Burst jobs read.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class RigVmLibrary
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesRigvmApi>> Slot = SharedStatic<ApiSlot<AgesRigvmApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesRigvmApi> s_Handle;

        public static SystemHandle<AgesRigvmApi> Handle
        {
            get
            {
                s_Handle ??= new SystemHandle<AgesRigvmApi>(AgesRigvmH.AGES_RIGVM_SYSTEM_NAME, "com.twest.ages.rigvm",
                    AgesRigvmH.AGES_RIGVM_API_MAJOR, Slot);
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }

        /// <summary>
        /// Registers a cooked blob under an id made from its bytes, once. AgesAssets
        /// keeps an aligned copy and registers it again in a hot-swapped library.
        /// </summary>
        public static ulong Register(byte[] blob)
        {
            if (blob == null || blob.Length == 0) throw new System.InvalidOperationException("the asset has not been cooked");
            ulong id = 14695981039346656037UL;
            foreach (byte b in blob) id = (id ^ b) * 1099511628211UL;
            if (id == 0) id = 1;
            AgesAssets.RegisterBytes(Handle, id, blob, "rig graph");
            return id;
        }
    }
}
