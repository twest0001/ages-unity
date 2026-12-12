// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Cameras
{
    /// <summary>The function table as Burst jobs see it.</summary>
    public static class CameraShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesCameraApi>> Slot = SharedStatic<ApiSlot<AgesCameraApi>>.GetOrCreate<Key>();
    }

    /// <summary>Host side of the ages_camera library.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class CameraSystem
    {
        public const string Name = "camera";
        public const string Package = "com.twest.ages.camera";

        static SystemHandle<AgesCameraApi> s_Handle;
        public static SystemHandle<AgesCameraApi> Handle =>
            s_Handle ??= new SystemHandle<AgesCameraApi>(Name, Package, AgesCameraH.AGES_CAMERA_API_MAJOR, CameraShared.Slot);

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif
    }
}
