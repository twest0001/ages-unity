// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using UnityEngine;

namespace Ages.Deform
{
    /// <summary>What jobs read to call ages_deform.</summary>
    public static class DeformShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesDeformApi>> Slot =
            SharedStatic<ApiSlot<AgesDeformApi>>.GetOrCreate<Key>();
    }

    /// <summary>The handle of the deform system library.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static class Deform
    {
        public const string Name = "deform";

        static SystemHandle<AgesDeformApi> s_Handle;

        public static SystemHandle<AgesDeformApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesDeformApi>(Name, "com.twest.ages.deform",
                        AgesDeformH.AGES_DEFORM_API_MAJOR, DeformShared.Slot);
                    s_Handle.Closed += DeformerSystem.ForgetNative;
                    HotSwap.Add(new DeformerSystem.Assets());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again first.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesDeformApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }
    }
}
