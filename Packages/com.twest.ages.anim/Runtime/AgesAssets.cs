// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>
    /// Cooked assets registered with each library (zero-copy, AGES_ASSET_REG_RETAIN)
    /// and re-registered under the same ids when the library is hot-swapped.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the libraries keep pointers into these bytes
    public static unsafe class AgesAssets
    {
        /// <summary>The functions every animation library's table starts with.</summary>
        [StructLayout(LayoutKind.Sequential)]
        struct AssetApi
        {
            public uint size;
            public uint version;
            public delegate* unmanaged[Cdecl]<void*, ulong, void*, ulong, uint, int> register;
            public delegate* unmanaged[Cdecl]<void*, ulong, int> unregister;
        }

        struct Entry
        {
            public IntPtr data;
            public long size;
        }

        sealed class Library : IHotSwapParticipant
        {
            public SystemHandle handle;
            public readonly Dictionary<ulong, Entry> entries = new Dictionary<ulong, Entry>();
            public readonly List<ulong> order = new List<ulong>(); // registration order = dependency order
            public string SystemName => handle.Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var a = (AssetApi*)api;
                foreach (ulong id in order)
                {
                    var e = entries[id];
                    int r = a->register(ctx, id, (void*)e.data, (ulong)e.size, AgesAnimTypesH.AGES_ASSET_REG_RETAIN);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] {SystemName}: the new build rejects asset {id:x16}: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }

        static readonly Dictionary<string, Library> s_Libraries = new Dictionary<string, Library>();

        static AssetApi* Api(SystemHandle handle) => (AssetApi*)handle.Desc->api;

        static Library Get(SystemHandle handle)
        {
            if (!s_Libraries.TryGetValue(handle.Name, out var library))
            {
                library = new Library { handle = handle };
                s_Libraries[handle.Name] = library;
                HotSwap.Add(library);
            }
            library.handle = handle;
            return library;
        }

        public static bool IsRegistered(SystemHandle handle, ulong id) =>
            s_Libraries.TryGetValue(handle.Name, out var l) && l.entries.ContainsKey(id);

        /// <summary>Registers an asset and what it depends on. MAIN thread.</summary>
        public static void Register(SystemHandle handle, AgesCookedAsset asset)
        {
            if (asset == null) throw new ArgumentNullException(nameof(asset));
            if (!asset.IsCooked)
                throw new InvalidOperationException($"{asset.name} is not cooked{(string.IsNullOrEmpty(asset.CookError) ? "" : ": " + asset.CookError)}");
            var library = Get(handle);
            if (library.entries.ContainsKey(asset.Id)) return;
            var dependencies = new List<AgesCookedAsset>();
            asset.CollectDependencies(dependencies);
            foreach (var d in dependencies) Register(handle, d);
            RegisterBytes(handle, asset.Id, asset.Blob, asset.name);
        }

        /// <summary>Registers a blob under an id the caller chose.</summary>
        public static void RegisterBytes(SystemHandle handle, ulong id, byte[] blob, string what)
        {
            var library = Get(handle);
            if (library.entries.ContainsKey(id)) return;
            var data = (byte*)UnsafeUtility.Malloc(blob.Length, 16, Allocator.Persistent);
            fixed (byte* source = blob) UnsafeUtility.MemCpy(data, source, blob.Length);
            handle.Complete();
            int r = Api(handle)->register(handle.Context, id, data, (ulong)blob.Length, AgesAnimTypesH.AGES_ASSET_REG_RETAIN);
            AgesHost.DrainLog();
            if (r < 0)
            {
                UnsafeUtility.Free(data, Allocator.Persistent);
                throw new AgesException($"asset_register({what}) in ages_{handle.Name}", r);
            }
            library.entries[id] = new Entry { data = (IntPtr)data, size = blob.Length };
            library.order.Add(id);
        }

        /// <summary>False while the library still uses the asset.</summary>
        public static bool Unregister(SystemHandle handle, ulong id)
        {
            if (!s_Libraries.TryGetValue(handle.Name, out var library) || !library.entries.TryGetValue(id, out var e))
                return true;
            handle.Complete();
            if (Api(handle)->unregister(handle.Context, id) < 0) return false;
            UnsafeUtility.Free((void*)e.data, Allocator.Persistent);
            library.entries.Remove(id);
            library.order.Remove(id);
            return true;
        }

        /// <summary>Unregisters everything not in use, dependants first.</summary>
        public static void ReleaseAll()
        {
            foreach (var library in s_Libraries.Values)
            {
                if (!library.handle.IsAttached) continue;
                for (int i = library.order.Count - 1; i >= 0; i--) Unregister(library.handle, library.order[i]);
            }
        }

#if UNITY_EDITOR
        // The library outlives a scripting-domain reload; the bytes it points at must not be forgotten.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReleaseBeforeReload() => UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += ReleaseAll;
#endif
    }
}
