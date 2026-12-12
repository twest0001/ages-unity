// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Audiograph
{
    /// <summary>What reads the function table of ages_audiograph.</summary>
    public static class AudioGraphShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesAgApi>> Slot = SharedStatic<ApiSlot<AgesAgApi>>.GetOrCreate<Key>();
    }

    /// <summary>The audiograph system: one handle to the library for the whole process.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class AudioGraphSystem
    {
        public const string Name = "audiograph";

        static SystemHandle<AgesAgApi> s_Handle;

        public static SystemHandle<AgesAgApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesAgApi>(Name, "com.twest.ages.audiograph",
                AgesAudiographH.AGES_AG_API_MAJOR, AudioGraphShared.Slot));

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
        public static SystemHandle<AgesAgApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        /// <summary>A named limit of the loaded library, or `fallback`.</summary>
        public static long Query(string key, long fallback)
        {
            var handle = Handle;
            if (!handle.IsAttached) return fallback;
            long value = 0;
            fixed (byte* k = AgesCore.Utf8(key))
                return handle.Desc->query(handle.Context, k, &value) >= 0 ? value : fallback;
        }
    }
}
