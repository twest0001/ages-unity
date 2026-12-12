// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Texgraph
{
    /// <summary>What reads the function table of ages_texgraph.</summary>
    public static class TextureGraphShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesTgApi>> Slot = SharedStatic<ApiSlot<AgesTgApi>>.GetOrCreate<Key>();
    }

    /// <summary>The texgraph system: one handle to the library for the whole process.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class TextureGraphSystem
    {
        public const string Name = "texgraph";

        static SystemHandle<AgesTgApi> s_Handle;

        public static SystemHandle<AgesTgApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesTgApi>(Name, "com.twest.ages.texgraph",
                AgesTexgraphH.AGES_TG_API_MAJOR, TextureGraphShared.Slot));

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Attach to the loaded library, or load it (from `path` if given).</summary>
        public static SystemHandle<AgesTgApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        public static void Check(int result, string what) => AgesCore.Check(result, what);
    }
}
