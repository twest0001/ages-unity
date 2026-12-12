// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>What Burst jobs read to call ages_stream.</summary>
    public static class StreamShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesStreamApi>> Slot = SharedStatic<ApiSlot<AgesStreamApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The stream system: its handle and the layouts registered with the library.
    /// Layouts are host assets: they are not in the state blob, so they are
    /// registered again into every new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class StreamSystem
    {
        public const string Name = "stream";
        public const string Package = "com.twest.ages.stream";

        sealed class Registration
        {
            public byte[] blob;
            public int users;
        }

        static SystemHandle<AgesStreamApi> s_Handle;
        static readonly Dictionary<ulong, Registration> s_Layouts = new Dictionary<ulong, Registration>();

        public static SystemHandle<AgesStreamApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesStreamApi>(Name, Package, AgesStreamH.AGES_STREAM_API_MAJOR, StreamShared.Slot);
                    s_Handle.Closed += s_Layouts.Clear;
                    HotSwap.Add(new Participant());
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
        public static SystemHandle<AgesStreamApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        /// <summary>
        /// Registers a cooked layout under `assetId`, counted per user. The library
        /// copies it; registering the same bytes twice is accepted.
        /// </summary>
        internal static void AddLayout(ulong assetId, byte[] blob)
        {
            var handle = Open();
            handle.Complete();
            int r;
            fixed (byte* p = blob)
                r = handle.Api.layout_register(handle.Context, assetId, p, (ulong)blob.Length);
            AgesHost.DrainLog();
            AgesCore.Check(r, "layout_register");
            Keep(assetId, blob);
        }

        /// <summary>Counts a layout the library already holds (re-attach after a script reload).</summary>
        internal static void Keep(ulong assetId, byte[] blob)
        {
            if (!s_Layouts.TryGetValue(assetId, out var entry)) s_Layouts[assetId] = entry = new Registration();
            entry.blob = blob;
            entry.users++;
        }

        internal static void ReleaseLayout(ulong assetId)
        {
            if (!s_Layouts.TryGetValue(assetId, out var entry) || --entry.users > 0) return;
            s_Layouts.Remove(assetId);
            if (!Handle.IsAttached) return;
            Handle.Complete();
            // ERR_STATE: a world this domain does not know about still uses it.
            Handle.Api.layout_unregister(Handle.Context, assetId);
            AgesHost.DrainLog();
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesStreamApi*)api;
                if (table->size < sizeof(AgesStreamApi)) return false;
                foreach (var pair in s_Layouts)
                    fixed (byte* p = pair.Value.blob)
                        if (table->layout_register(ctx, pair.Key, p, (ulong)pair.Value.blob.Length) < 0)
                        {
                            Debug.LogError($"[ages stream] layout {pair.Key:X16} was refused by the new image");
                            return false;
                        }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => StreamingWorld.ResyncAll();
        }
    }
}
