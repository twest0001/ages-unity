// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>What Burst jobs read to call ages_cloth.</summary>
    public static class ClothShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesClothApi>> Slot = SharedStatic<ApiSlot<AgesClothApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The cloth system: its handle and the cooked blobs (assets and render bindings)
    /// registered with the library. Blob ids are content hashes, so the same bytes always
    /// register under the same id, and every blob is registered again into a new image
    /// before its state moves across (a hot swap).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class ClothSystem
    {
        public const string Name = "cloth";
        public const string Package = "com.twest.ages.cloth";

        sealed class Blob
        {
            public byte[] Bytes;
            public int Uses;
            public bool IsBinding;
        }

        static SystemHandle<AgesClothApi> s_Handle;
        static readonly Dictionary<ulong, Blob> s_Blobs = new Dictionary<ulong, Blob>();

        /// <summary>Raised before the library's registrations go away (script reload, library close).</summary>
        public static event Action Releasing;

        public static SystemHandle<AgesClothApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesClothApi>(Name, Package, AgesClothH.AGES_CLOTH_API_MAJOR, ClothShared.Slot);
                    s_Handle.Closed += s_Blobs.Clear;
                    HotSwap.Add(new Assets());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // The library survives a script reload, the managed handles to its instances do
        // not: release everything before the reload and find the library again after it.
        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload()
        {
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= ReleaseAll;
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += ReleaseAll;
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        static void ReleaseAll()
        {
            if (s_Handle == null || !s_Handle.IsAttached) return;
            s_Handle.Complete();
            Releasing?.Invoke(); // schedulers destroy their instances
            UnregisterAll();
        }

        public static SystemHandle<AgesClothApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        public static bool IsOpen => s_Handle != null && s_Handle.IsAttached;

        /// <summary>FNV-1a-64 of a blob: its registration id.</summary>
        public static ulong HashBytes(byte[] bytes)
        {
            ulong h = 14695981039346656037UL;
            for (int i = 0; i < bytes.Length; i++) h = unchecked((h ^ bytes[i]) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        /// <summary>Registers a cooked blob (or counts another use of it) and returns its id.</summary>
        public static ulong Acquire(byte[] bytes, bool isBinding)
        {
            if (bytes == null || bytes.Length == 0) throw new ArgumentException("the blob is empty: cook the cloth asset first");
            Open();
            ulong id = HashBytes(bytes);
            if (s_Blobs.TryGetValue(id, out var blob))
            {
                blob.Uses++;
                return id;
            }
            Handle.Complete();
            int r = Register(id, bytes, Handle.Context, ref Handle.Api);
            // STATE: these bytes are already registered under their own hash.
            if (r != AgesAbiH.AGES_ERR_STATE) AgesCore.Check(r, "cloth asset_register");
            s_Blobs[id] = new Blob { Bytes = bytes, Uses = 1, IsBinding = isBinding };
            return id;
        }

        /// <summary>Drops one use; the blob is unregistered with the last one. Destroy instances first.</summary>
        public static void Release(ulong id)
        {
            if (!s_Blobs.TryGetValue(id, out var blob) || --blob.Uses > 0) return;
            if (!IsOpen) { s_Blobs.Remove(id); return; }
            Handle.Complete();
            if (Handle.Api.asset_unregister(Handle.Context, id) >= 0) s_Blobs.Remove(id);
            else blob.Uses = 0; // still in use inside the library: keep it for the next swap
        }

        static void UnregisterAll()
        {
            // Bindings first: an asset cannot go while a binding uses it.
            foreach (bool bindings in new[] { true, false })
                foreach (var pair in new List<KeyValuePair<ulong, Blob>>(s_Blobs))
                    if (pair.Value.IsBinding == bindings && Handle.Api.asset_unregister(Handle.Context, pair.Key) >= 0)
                        s_Blobs.Remove(pair.Key);
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesClothApi api)
        {
            fixed (byte* p = blob)
                return api.asset_register(ctx, id, p, (ulong)blob.Length, 0);
        }

        /// <summary>The 5.9 default config converted to the host's units (metres).</summary>
        public static AgesClothConfig DefaultConfig()
        {
            Open();
            var config = new AgesClothConfig { size = (uint)sizeof(AgesClothConfig), version = AgesClothConfigH.AGES_CLOTH_CONFIG_VERSION };
            AgesCore.Check(Handle.Api.config_default(Handle.Context, &config), "cloth config_default");
            return config;
        }

        public static AgesClothStats Stats()
        {
            var stats = new AgesClothStats { size = (uint)sizeof(AgesClothStats), version = AgesClothH.AGES_CLOTH_DESC_VERSION };
            if (IsOpen) AgesCore.Check(Handle.Api.stats(Handle.Context, &stats), "cloth stats");
            return stats;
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

        public delegate int WriterCall(AgesWriter* writer);

        /// <summary>Runs a native call that streams its output into an ages_writer and returns the bytes.</summary>
        public static byte[] CollectOutput(string what, WriterCall call)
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
                AgesCore.Check(call(&writer), what);
                AgesHost.DrainLog();
                return stream.ToArray();
            }
            catch (AgesException)
            {
                AgesHost.DrainLog(); // the library's log says what was wrong
                throw;
            }
            finally { pin.Free(); }
        }

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesClothApi table = *(AgesClothApi*)api;
                foreach (bool bindings in new[] { false, true }) // assets before the bindings cooked for them
                    foreach (var pair in s_Blobs)
                    {
                        if (pair.Value.IsBinding != bindings) continue;
                        int r = Register(pair.Key, pair.Value.Bytes, ctx, ref table);
                        if (r < 0)
                        {
                            Debug.LogWarning($"[ages] cloth blob {pair.Key:x16} did not register into the new image: {AgesCore.ResultName(r)}");
                            return false;
                        }
                    }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
