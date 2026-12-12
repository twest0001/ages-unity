// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.AudioMod
{
    /// <summary>What reads the function table of ages_audiomod.</summary>
    public static class AudioModShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesAmApi>> Slot = SharedStatic<ApiSlot<AgesAmApi>>.GetOrCreate<Key>();
    }

    /// <summary>The audiomod system: one handle to the library for the whole process.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class AudioModSystem
    {
        public const string Name = "audiomod";

        static SystemHandle<AgesAmApi> s_Handle;

        public static SystemHandle<AgesAmApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesAmApi>(Name, "com.twest.ages.audiomod",
                AgesAudiomodH.AGES_AM_API_MAJOR, AudioModShared.Slot));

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
        public static SystemHandle<AgesAmApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }
    }
}
