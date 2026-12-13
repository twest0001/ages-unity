// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.IK
{
    /// <summary>The function table as Burst jobs see it.</summary>
    public static class IkShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesIkApi>> Slot = SharedStatic<ApiSlot<AgesIkApi>>.GetOrCreate<Key>();
    }

    /// <summary>Host side of the ages_ik library.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class IkSystem
    {
        public const string Name = "ik";
        public const string Package = "com.twest.ages.ik";

        static SystemHandle<AgesIkApi> s_Handle;
        public static SystemHandle<AgesIkApi> Handle =>
            s_Handle ??= new SystemHandle<AgesIkApi>(Name, Package, AgesIkH.AGES_IK_API_MAJOR, IkShared.Slot);

        /// <summary>The library, opened on first use.</summary>
        public static SystemHandle<AgesIkApi> Open()
        {
            var handle = Handle;
            if (!handle.IsAttached) handle.Open();
            else if (IkShared.Slot.Data.ctx == null) handle.Refresh();
            return handle;
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
            // The library keeps its characters across a script reload; the managed owners are gone, so drop them.
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += AgesIkRig.DestroyLeaked;
        }
#endif
    }
}
