// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>An ages_writer that collects everything into a byte array. Main thread.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static unsafe class WriterSink
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;
        static readonly MemoryStream s_Stream = new MemoryStream();

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                s_Stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        /// <summary>Runs <paramref name="call"/> with an AgesWriter* and returns what it wrote.</summary>
        public static byte[] Capture(Func<IntPtr, int> call, string what)
        {
            s_Stream.SetLength(0);
            var writer = new AgesWriter
            {
                write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
            };
            int r = call((IntPtr)(&writer));
            AgesHost.DrainLog();
            AgesCore.Check(r, what);
            return s_Stream.ToArray();
        }
    }
}
