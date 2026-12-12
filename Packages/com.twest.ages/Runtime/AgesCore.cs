// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Text;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages
{
    public sealed class AgesException : Exception
    {
        public readonly int Result;
        public AgesException(string what, int result) : base($"{what} failed: {AgesCore.ResultName(result)} ({result})") => Result = result;
        /// <summary>A message that is already complete (a repeated failure that was logged once).</summary>
        internal AgesException(string message, int result, bool complete) : base(message) => Result = result;
    }

    public static unsafe class AgesCore
    {
        /// <summary>Shown in every AGES window header, the About window and the native ages_loader_about().</summary>
        public const string ForkDisclosure =
            "Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.";

        /// <summary>Release, disclosure and licence summary from the native loader (ages_loader_about).</summary>
        public static string About()
        {
            try { return System.Runtime.InteropServices.Marshal.PtrToStringUTF8((IntPtr)AgesLoaderNative.ages_loader_about()); }
            catch (Exception) { return ForkDisclosure + " (native loader not available)"; }
        }

        /// <summary>Throws on a negative ages_result.</summary>
        public static void Check(int result, string what)
        {
            if (result < 0) throw new AgesException(what, result);
        }

        public static string ResultName(int r)
        {
            switch (r)
            {
                case AgesAbiH.AGES_OK: return "OK";
                case AgesAbiH.AGES_ERR_INVALID_ARG: return "INVALID_ARG";
                case AgesAbiH.AGES_ERR_INVALID_HANDLE: return "INVALID_HANDLE";
                case AgesAbiH.AGES_ERR_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
                case AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL: return "BUFFER_TOO_SMALL";
                case AgesAbiH.AGES_ERR_VERSION: return "VERSION";
                case AgesAbiH.AGES_ERR_CORRUPT_DATA: return "CORRUPT_DATA";
                case AgesAbiH.AGES_ERR_STATE: return "STATE";
                case AgesAbiH.AGES_ERR_NOT_FOUND: return "NOT_FOUND";
                case AgesAbiH.AGES_ERR_UNSUPPORTED: return "UNSUPPORTED";
                case AgesAbiH.AGES_ERR_IO: return "IO";
                case AgesAbiH.AGES_ERR_INTERNAL: return "INTERNAL";
                default:
                    return r <= AgesAbiH.AGES_ERR_SYSTEM_FIRST && r >= AgesAbiH.AGES_ERR_SYSTEM_LAST
                        ? "SYSTEM_ERROR" : "UNKNOWN"; // the system's header names them
            }
        }

        /// <summary>32-bit name id (FNV-1a over UTF-8), identical to ages_name_id in ages_abi.h.</summary>
        public static uint NameId(string name)
        {
            uint h = 2166136261u;
            foreach (byte b in Encoding.UTF8.GetBytes(name ?? ""))
            {
                if (b == 0) break;
                h = unchecked((h ^ b) * 16777619u);
            }
            return h;
        }

        /// <summary>
        /// Case-insensitive tag id (ASCII A-Z folded to lower case), identical to
        /// ages_tag_id in ages_tags.h. Id 0 is "no tag".
        /// </summary>
        public static uint TagId(string name)
        {
            uint h = 2166136261u;
            foreach (byte b in Encoding.UTF8.GetBytes(name ?? ""))
            {
                if (b == 0) break;
                byte c = b >= (byte)'A' && b <= (byte)'Z' ? (byte)(b + 32) : b;
                h = unchecked((h ^ c) * 16777619u);
            }
            return h;
        }

        /// <summary>NUL-terminated UTF-8 copy of a string, for passing as const char*.</summary>
        public static byte[] Utf8(string s)
        {
            var bytes = new byte[Encoding.UTF8.GetByteCount(s) + 1];
            Encoding.UTF8.GetBytes(s, 0, s.Length, bytes, 0);
            return bytes;
        }

        public static string FromUtf8(byte* p, int max = int.MaxValue)
        {
            if (p == null) return "";
            int n = 0;
            while (n < max && p[n] != 0) n++;
            return Encoding.UTF8.GetString(p, n);
        }

        public static AgesView View<T>(NativeArray<T> a) where T : unmanaged =>
            new AgesView { data = a.GetUnsafePtr(), count = (ulong)a.Length, stride = (uint)sizeof(T) };

        public static AgesCview ReadView<T>(NativeArray<T> a) where T : unmanaged =>
            new AgesCview { data = a.GetUnsafeReadOnlyPtr(), count = (ulong)a.Length, stride = (uint)sizeof(T) };

        /// <summary>Grows a persistent array to at least `length` elements. Contents are not kept.</summary>
        public static void Reserve<T>(ref NativeArray<T> array, int length) where T : unmanaged
        {
            if (array.IsCreated && array.Length >= length) return;
            if (array.IsCreated) array.Dispose();
            array = new NativeArray<T>(Math.Max(16, UnityEngine.Mathf.NextPowerOfTwo(length)), Allocator.Persistent);
        }
    }
}
