// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;

namespace Ages.Replay
{
    /// <summary>What Burst jobs read to call ages_replay.</summary>
    public static class ReplayShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesReplayApi>> Slot = SharedStatic<ApiSlot<AgesReplayApi>>.GetOrCreate<Key>();
    }

    /// <summary>The replay system: the library's handle and the live recorder and player counts.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class ReplaySystem
    {
        public const string Name = "replay";
        public const string Package = "com.twest.ages.replay";

        static SystemHandle<AgesReplayApi> s_Handle;

        /// <summary>Native recorders this binding has created and not destroyed.</summary>
        public static int LiveRecorders { get; internal set; }
        /// <summary>Native players this binding has created and not destroyed.</summary>
        public static int LivePlayers { get; internal set; }

        public static SystemHandle<AgesReplayApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesReplayApi>(Name, Package, AgesReplayH.AGES_REPLAY_API_MAJOR, ReplayShared.Slot);
                    s_Handle.Closed += () => { LiveRecorders = 0; LivePlayers = 0; };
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
            if (AgesHost.WasInitialized) Handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesReplayApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        /// <summary>True when the library is loaded or can be loaded. Never throws.</summary>
        public static bool TryOpen(out string error)
        {
            try
            {
                Open();
                error = null;
                return true;
            }
            catch (Exception e) when (e is DllNotFoundException || e is AgesException || e is FileNotFoundException ||
                                      e is EntryPointNotFoundException || e is InvalidOperationException || e is BadImageFormatException)
            {
                error = e.Message;
                return false;
            }
        }

        // ---- ages_writer over a managed stream ----------------------------------

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (Stream)GCHandle.FromIntPtr((IntPtr)user).Target;
                stream.Write(new ReadOnlySpan<byte>(data, checked((int)size)));
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                UnityEngine.Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        internal delegate int WriterCall(AgesWriter* writer);

        /// <summary>Runs a call that streams its output through an ages_writer into <paramref name="stream"/>.</summary>
        internal static int WithWriter(Stream stream, WriterCall call)
        {
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                return call(&writer);
            }
            finally { pin.Free(); }
        }
    }
}
