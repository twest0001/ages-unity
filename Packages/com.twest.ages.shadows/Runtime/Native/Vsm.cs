// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;
using UnityEngine;

namespace Ages.Shadows
{
    /// <summary>What Burst jobs read to call ages_vsm.</summary>
    public static class VsmShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesVsmApi>> Slot = SharedStatic<ApiSlot<AgesVsmApi>>.GetOrCreate<Key>();
    }

    /// <summary>The vsm system: its library handle and its hot-swap guard.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class Vsm
    {
        public const string Name = "vsm";
        public const string Package = "com.twest.ages.shadows";

        static SystemHandle<AgesVsmApi> s_Handle;

        public static SystemHandle<AgesVsmApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesVsmApi>(Name, Package, AgesVsmH.AGES_VSM_API_MAJOR, VsmShared.Slot);
                    HotSwap.Add(new GpuFormatGuard());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Attach to the loaded library, or load it (from `path` if given).</summary>
        public static SystemHandle<AgesVsmApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        /// <summary>Swaps committed since load; the world re-checks its GPU resources when it changes.</summary>
        public static int SwapCount { get; private set; }

        /// <summary>
        /// A new image whose GPU formats differ from the loaded shaders is refused:
        /// the shaders must be rebuilt and reimported first.
        /// </summary>
        sealed class GpuFormatGuard : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = *(AgesVsmApi*)api;
                var desc = new AgesVsmResourceDesc { size = (uint)sizeof(AgesVsmResourceDesc), version = AgesVsmH.AGES_VSM_RESOURCE_DESC_VERSION };
                if (table.get_resource_desc(ctx, &desc) < 0 || desc.gpu_format != AgesVsmH.AGES_VSM_GPU_FORMAT)
                {
                    Debug.LogWarning($"[ages] vsm swap refused: the new library writes GPU format {desc.gpu_format}, " +
                                     $"the shaders read {AgesVsmH.AGES_VSM_GPU_FORMAT}");
                    return false;
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => SwapCount++;
        }
    }
}
