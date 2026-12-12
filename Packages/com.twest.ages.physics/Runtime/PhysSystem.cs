// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>What Burst jobs read to call ages_phys.</summary>
    public static class PhysShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesPhysApi>> Slot = SharedStatic<ApiSlot<AgesPhysApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The phys system: its handle, and the host-owned assets (cooked geometry and
    /// materials) registered with the library. Assets are not in the state blob, so
    /// they are registered again under the same ids into every new image (hot-swap).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class PhysSystem
    {
        public const string Name = "phys";
        public const string Package = "com.twest.ages.physics";

        struct Geometry
        {
            public NativeArray<byte> Blob; // pinned: the library keeps a pointer to it
        }

        static SystemHandle<AgesPhysApi> s_Handle;
        static readonly Dictionary<ulong, Geometry> s_Geometry = new Dictionary<ulong, Geometry>();
        static readonly Dictionary<ulong, AgesPhysMaterial> s_Materials = new Dictionary<ulong, AgesPhysMaterial>();

        /// <summary>Raised before the library is swapped or shut down: detach anything that holds a pointer into it.</summary>
        public static event Action ProviderInvalidated;
        /// <summary>Raised after a committed hot-swap.</summary>
        public static event Action Swapped;

        public static SystemHandle<AgesPhysApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesPhysApi>(Name, Package, AgesPhysH.AGES_PHYS_API_MAJOR, PhysShared.Slot);
                    s_Handle.Closed += ReleaseAssetMemory;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

        public static bool IsAttached => s_Handle != null && s_Handle.IsAttached;
        public static void* Context => Handle.Context;
        public static ref AgesPhysApi Api => ref Handle.Api;

        public static int RegisteredGeometryCount => s_Geometry.Count;
        public static int RegisteredMaterialCount => s_Materials.Count;
        public static long RegisteredGeometryBytes
        {
            get
            {
                long n = 0;
                foreach (var g in s_Geometry.Values) n += g.Blob.Length;
                return n;
            }
        }

        public static void Open()
        {
            Handle.Open();
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += () =>
            {
                // Managed code is about to go away: the library must not keep pointers
                // into memory only we can free.
                AgesPhysicsWorld.TeardownAll();
                ReleaseAssets();
            };
        }
#endif

        // ---- geometry ---------------------------------------------------------

        /// <summary>Registers a cooked blob under `id` (once) and keeps it pinned.</summary>
        public static void EnsureGeometry(ulong id, byte[] blob)
        {
            if (s_Geometry.ContainsKey(id)) return;
            var pinned = new NativeArray<byte>(blob.Length, Allocator.Persistent, NativeArrayOptions.UninitializedMemory);
            pinned.CopyFrom(blob);
            int r = Api.geometry_register(Context, id, pinned.GetUnsafeReadOnlyPtr(), (ulong)pinned.Length, AgesPhysH.AGES_PHYS_REG_RETAIN);
            if (r < 0)
            {
                pinned.Dispose();
                AgesCore.Check(r, $"geometry_register({id:x16})");
            }
            s_Geometry[id] = new Geometry { Blob = pinned };
        }

        public static bool HasGeometry(ulong id) => s_Geometry.ContainsKey(id);

        public static AgesPhysGeometryInfo GeometryInfo(ulong id)
        {
            var info = new AgesPhysGeometryInfo
            {
                size = (uint)sizeof(AgesPhysGeometryInfo),
                version = AgesPhysH.AGES_PHYS_GEOMETRY_INFO_VERSION,
            };
            AgesCore.Check(Api.geometry_info(Context, id, &info), "geometry_info");
            return info;
        }

        /// <summary>Triangles of a registered hull, mesh or height field in shape-local space at scale 1.</summary>
        public static (Vector3[] points, int[] indices) GeometryTriangles(ulong id)
        {
            uint pointCount = 0, indexCount = 0;
            var none = default(AgesView);
            int r = Api.geometry_triangles(Context, id, &none, &none, &pointCount, &indexCount);
            if (r < 0 && r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "geometry_triangles");
            var points = new Vector3[pointCount];
            var indices = new int[indexCount];
            if (pointCount == 0 || indexCount == 0) return (points, indices);
            fixed (Vector3* p = points)
            fixed (int* i = indices)
            {
                var pv = new AgesView { data = p, count = pointCount, stride = (uint)sizeof(Vector3) };
                var iv = new AgesView { data = i, count = indexCount, stride = sizeof(int) };
                AgesCore.Check(Api.geometry_triangles(Context, id, &pv, &iv, &pointCount, &indexCount), "geometry_triangles");
            }
            return (points, indices);
        }

        // ---- materials ---------------------------------------------------------

        /// <summary>Creates or replaces a material. Replacing updates every shape that uses it at the next step.</summary>
        public static void SetMaterial(ulong id, in AgesPhysMaterial material)
        {
            if (s_Materials.TryGetValue(id, out var old) && Same(old, material)) return;
            var copy = material;
            AgesCore.Check(Api.material_set(Context, id, &copy), "material_set");
            s_Materials[id] = material;
        }

        public static bool HasMaterial(ulong id) => s_Materials.ContainsKey(id);

        static bool Same(in AgesPhysMaterial a, in AgesPhysMaterial b)
        {
            fixed (AgesPhysMaterial* pa = &a)
            fixed (AgesPhysMaterial* pb = &b)
                return UnsafeUtility.MemCmp(pa, pb, sizeof(AgesPhysMaterial)) == 0;
        }

        // ---- lifetime ----------------------------------------------------------

        /// <summary>
        /// Unregisters every geometry and material. Only valid once no world uses them
        /// (the last world to go calls this).
        /// </summary>
        internal static void ReleaseAssets()
        {
            if (IsAttached)
            {
                foreach (var id in s_Geometry.Keys) Api.geometry_unregister(Context, id);
                foreach (var id in s_Materials.Keys) Api.material_remove(Context, id);
            }
            ReleaseAssetMemory();
        }

        static void ReleaseAssetMemory()
        {
            foreach (var g in s_Geometry.Values)
                if (g.Blob.IsCreated) g.Blob.Dispose();
            s_Geometry.Clear();
            s_Materials.Clear();
        }

        internal static void InvalidateProviders() => ProviderInvalidated?.Invoke();

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesPhysApi*)api;
                foreach (var kv in s_Geometry)
                {
                    int r = table->geometry_register(ctx, kv.Key, kv.Value.Blob.GetUnsafeReadOnlyPtr(), (ulong)kv.Value.Blob.Length,
                                                     AgesPhysH.AGES_PHYS_REG_RETAIN);
                    if (r < 0)
                    {
                        Debug.LogError($"[ages:phys] the new library rejected geometry {kv.Key:x16}: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                foreach (var kv in s_Materials)
                {
                    var m = kv.Value;
                    int r = table->material_set(ctx, kv.Key, &m);
                    if (r < 0)
                    {
                        Debug.LogError($"[ages:phys] the new library rejected material {kv.Key:x16}: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                // The old image is about to go: nothing may keep a function pointer into it.
                InvalidateProviders();
                AgesPhysicsWorld.CompleteAllJobs();
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => Swapped?.Invoke();
        }

        internal static ulong Fnv64(byte* data, long length, ulong h = 14695981039346656037UL)
        {
            for (long i = 0; i < length; i++) h = unchecked((h ^ data[i]) * 1099511628211UL);
            return h;
        }

        internal static ulong Fnv64(string s, ulong h = 14695981039346656037UL)
        {
            var bytes = System.Text.Encoding.UTF8.GetBytes(s);
            fixed (byte* p = bytes) return Fnv64(p, bytes.Length, h);
        }

        internal static ulong Fnv64(ulong value, ulong h = 14695981039346656037UL) => Fnv64((byte*)&value, 8, h);

        /// <summary>Ids are nonzero by contract.</summary>
        internal static ulong NonZero(ulong id) => id == 0 ? 1UL : id;
    }
}
