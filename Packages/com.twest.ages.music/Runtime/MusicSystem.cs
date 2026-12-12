// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Music
{
    /// <summary>What reads the function table of ages_music.</summary>
    public static class MusicShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesMusApi>> Slot = SharedStatic<ApiSlot<AgesMusApi>>.GetOrCreate<Key>();
    }

    /// <summary>The music system: one handle to the library for the whole process.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static class MusicSystem
    {
        public const string Name = "music";

        static SystemHandle<AgesMusApi> s_Handle;

        public static SystemHandle<AgesMusApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesMusApi>(Name, "com.twest.ages.music",
                AgesMusicH.AGES_MUS_API_MAJOR, MusicShared.Slot));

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
        public static SystemHandle<AgesMusApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }
    }
}
