// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;
using UnityEngine;

namespace Ages.Destruct
{
    /// <summary>What Burst jobs read to call ages_destruct.</summary>
    public static class DestructShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesDestructApi>> Slot = SharedStatic<ApiSlot<AgesDestructApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The destruct system: its handle and the collection assets registered with the
    /// library. Assets are not in the state blob, so they are registered again under
    /// the same ids into every new image (hot-swap).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class DestructSystem
    {
        public const string Name = "destruct";
        public const string Package = "com.twest.ages.destruct";

        static SystemHandle<AgesDestructApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Assets = new Dictionary<ulong, byte[]>();

        /// <summary>Raised after a committed hot-swap.</summary>
        public static event Action Swapped;

        public static SystemHandle<AgesDestructApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesDestructApi>(Name, Package, AgesDestructH.AGES_DESTRUCT_API_MAJOR, DestructShared.Slot);
                    s_Handle.Closed += s_Assets.Clear;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

        public static void* Context => Handle.Context;
        public static ref AgesDestructApi Api => ref Handle.Api;

        public static void Open() => Handle.Open();

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Registers a cooked collection under `id`, once.</summary>
        public static void EnsureAsset(ulong id, byte[] blob)
        {
            Open();
            if (s_Assets.ContainsKey(id)) return;
            fixed (byte* p = blob)
            {
                int r = Api.asset_register(Context, id, p, (ulong)blob.Length);
                // ERR_STATE: registered before a script reload cleared our table.
                if (r != AgesAbiH.AGES_ERR_STATE) AgesCore.Check(r, $"asset_register({id:x16})");
            }
            s_Assets[id] = blob;
        }

        public static ulong Fnv64(byte[] bytes)
        {
            ulong h = 14695981039346656037UL;
            foreach (byte b in bytes) h = unchecked((h ^ b) * 1099511628211UL);
            return h;
        }

        // ---- ages_writer --------------------------------------------------------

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

        internal delegate int WriterCall(AgesWriter* writer);

        internal static byte[] Collect(string what, WriterCall call)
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
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesDestructApi*)api;
                foreach (var kv in s_Assets)
                {
                    fixed (byte* p = kv.Value)
                    {
                        int r = table->asset_register(ctx, kv.Key, p, (ulong)kv.Value.Length);
                        if (r < 0)
                        {
                            Debug.LogError($"[ages:destruct] the new library rejected collection {kv.Key:x16}: {AgesCore.ResultName(r)}");
                            return false;
                        }
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => Swapped?.Invoke();
        }
    }

    internal static class DestructConvert
    {
        public static AgesVec3 ToAges(this Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(this AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToAges(this Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion ToUnity(this AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);
        public static AgesTransform Pose(Vector3 position, Quaternion rotation) => new AgesTransform
        {
            pos = position.ToAges(),
            rot = rotation.normalized.ToAges(),
            scale = new AgesVec3 { x = 1, y = 1, z = 1 },
        };
    }
}
