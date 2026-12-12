// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using Ages;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// The sky library with a host of its own where one unit is a centimetre, for
    /// the units check. It opens the same file the loader runs and calls its one
    /// exported entry point.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed unsafe class CentimetreBackend : IDisposable
    {
        [StructLayout(LayoutKind.Sequential)]
        struct PluginDesc
        {
            public uint size, version, abiMajor, abiMinor;
            public byte* name, buildId;
            public uint apiMajor, apiMinor, stateSchema, stateSchemaMin;
            public ulong capabilities;
            public delegate* unmanaged[Cdecl]<AgesHostApi*, void**, int> init;
            public delegate* unmanaged[Cdecl]<void*, void> shutdown;
            public void* stateSave, stateLoad, query;
            public void* api;
        }

#if UNITY_EDITOR_WIN
        // Windows opens libraries with kernel32 only; libdl is never named in a Windows editor.
        [DllImport("kernel32", EntryPoint = "LoadLibraryW", CharSet = CharSet.Unicode)] static extern IntPtr OpenLibrary(string path);
        [DllImport("kernel32", EntryPoint = "GetProcAddress", CharSet = CharSet.Ansi)] static extern IntPtr FindSymbol(IntPtr module, string name);
        static IntPtr Open(string path) => OpenLibrary(path);
#else
        // Linux (and macOS) open libraries with dlopen. libdl.so.2 exists on every glibc Linux.
        [DllImport("libdl.so.2", EntryPoint = "dlopen")] static extern IntPtr OpenLibrary(string path, int flags);
        [DllImport("libdl.so.2", EntryPoint = "dlsym")] static extern IntPtr FindSymbol(IntPtr module, string name);
        static IntPtr Open(string path) => OpenLibrary(path, 2 /* RTLD_NOW */);
#endif

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate IntPtr EntryFn(uint abiMajor);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void* AllocFn(void* user, ulong size, ulong align, uint tag);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void FreeFn(void* user, void* memory);

        static readonly AllocFn s_Alloc = Alloc;
        static readonly FreeFn s_Free = Free;

        [AOT.MonoPInvokeCallback(typeof(AllocFn))]
        static void* Alloc(void* user, ulong size, ulong align, uint tag)
        {
            if (align < 16) align = 16;
            if (size > int.MaxValue / 2) return null;
            var raw = (byte*)Marshal.AllocHGlobal((IntPtr)(long)(size + align + (ulong)sizeof(void*)));
            var p = (byte*)(((ulong)raw + (ulong)sizeof(void*) + align - 1) & ~(align - 1));
            ((void**)p)[-1] = raw;
            return p;
        }

        [AOT.MonoPInvokeCallback(typeof(FreeFn))]
        static void Free(void* user, void* memory)
        {
            if (memory != null) Marshal.FreeHGlobal((IntPtr)((void**)memory)[-1]);
        }

        readonly AgesSpace* _space;
        readonly AgesHostApi* _host;
        PluginDesc* _desc;
        void* _ctx;

        [field: RefreshedOnSwap("its own library, opened outside the loader, never hot-swapped")]
        public SkyBackend Backend { get; }

        public CentimetreBackend()
        {
            string path = SystemPaths.Resolve(SkySystem.Handle);
            IntPtr module = Open(path);
            if (module == IntPtr.Zero) throw new InvalidOperationException("cannot open " + path);
            IntPtr symbol = FindSymbol(module, "ages_plugin_get");
            if (symbol == IntPtr.Zero) throw new InvalidOperationException("no ages_plugin_get in " + path);

            _space = (AgesSpace*)Marshal.AllocHGlobal(sizeof(AgesSpace));
            *_space = new AgesSpace
            {
                size = (uint)sizeof(AgesSpace),
                version = AgesAbiH.AGES_SPACE_VERSION,
                up = new AgesVec3 { y = 1 },
                forward = new AgesVec3 { z = 1 },
                right = new AgesVec3 { x = 1 },
                handedness = AgesAbiH.AGES_HANDED_LEFT,
                meters_per_unit = 0.01f,
            };
            _host = (AgesHostApi*)Marshal.AllocHGlobal(sizeof(AgesHostApi));
            *_host = new AgesHostApi
            {
                size = (uint)sizeof(AgesHostApi),
                version = AgesAbiH.AGES_HOST_API_VERSION,
                space = _space,
                mem_alloc = (delegate* unmanaged[Cdecl]<void*, ulong, ulong, uint, void*>)Marshal.GetFunctionPointerForDelegate(s_Alloc),
                mem_free = (delegate* unmanaged[Cdecl]<void*, void*, void>)Marshal.GetFunctionPointerForDelegate(s_Free),
            };

            var entry = Marshal.GetDelegateForFunctionPointer<EntryFn>(symbol);
            _desc = (PluginDesc*)entry(AgesAbiH.AGES_ABI_MAJOR);
            if (_desc == null) throw new InvalidOperationException("the library refuses this ABI");
            void* ctx;
            AgesCore.Check(_desc->init(_host, &ctx), "ages_sky init");
            _ctx = ctx;
            Backend = new SkyBackend { api = *(AgesSkyApi*)_desc->api, ctx = ctx, metersPerUnit = 0.01f };
        }

        public void Dispose()
        {
            if (_ctx != null) _desc->shutdown(_ctx);
            _ctx = null;
            Marshal.FreeHGlobal((IntPtr)_host);
            Marshal.FreeHGlobal((IntPtr)_space);
        }
    }
}
