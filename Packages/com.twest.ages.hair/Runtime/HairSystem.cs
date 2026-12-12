// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;
using UnityEngine;

namespace Ages.Hair
{
    /// <summary>What Burst jobs read to call ages_hair.</summary>
    public static class HairShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesHairApi>> Slot = SharedStatic<ApiSlot<AgesHairApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "hair" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class HairSystem
    {
        public const string Name = "hair";
        public const string Package = "com.twest.ages.hair";

        static SystemHandle<AgesHairApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesHairApi> Handle =>
            s_Handle ?? (s_Handle = new SystemHandle<AgesHairApi>(Name, Package, AgesHairH.AGES_HAIR_API_MAJOR, HairShared.Slot));

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static bool TryOpen()
        {
            try
            {
                Handle.Open();
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:hair] cannot use the hair library: {e.Message}");
                }
                return false;
            }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        internal delegate int Cook(AgesWriter* writer);

        /// <summary>Runs a cooking call and returns the blob it wrote.</summary>
        internal static byte[] CollectBlob(Cook cook, string what)
        {
            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                AgesCore.Check(cook(&writer), what);
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }
    }
}
