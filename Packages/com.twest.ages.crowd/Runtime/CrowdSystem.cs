// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>What Burst jobs read to call ages_crowd.</summary>
    public static class CrowdShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesCrowdApi>> Slot = SharedStatic<ApiSlot<AgesCrowdApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The crowd system: its handle and the assets registered with the library.
    /// Graphs and agent types are not in the state blob, so they are registered
    /// again into every new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class CrowdSystem
    {
        public const string Name = "crowd";
        public const string Package = "com.twest.ages.crowd";
        const string StoreKey = "Ages.Crowd.Assets";

        [Serializable] class GraphEntry { public ulong id; public string blob; }
        [Serializable] class TypeEntry { public ulong id; public string data; }
        [Serializable] class Store { public List<GraphEntry> graphs = new List<GraphEntry>(); public List<TypeEntry> types = new List<TypeEntry>(); }

        static SystemHandle<AgesCrowdApi> s_Handle;
        static Store s_Store;

        public static SystemHandle<AgesCrowdApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesCrowdApi>(Name, Package, AgesCrowdH.AGES_CROWD_API_MAJOR, CrowdShared.Slot);
                    HotSwap.Add(new Assets());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesCrowdApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        static Store Registry
        {
            get
            {
                if (s_Store != null) return s_Store;
#if UNITY_EDITOR
                string json = UnityEditor.SessionState.GetString(StoreKey, "");
                if (json.Length > 0) s_Store = JsonUtility.FromJson<Store>(json);
#endif
                return s_Store ?? (s_Store = new Store());
            }
        }

        static void SaveRegistry()
        {
#if UNITY_EDITOR
            UnityEditor.SessionState.SetString(StoreKey, JsonUtility.ToJson(Registry));
#endif
        }

        // ---- graphs and agent types --------------------------------------

        /// <summary>Registers a cooked graph. A different blob under the same id replaces it, if no world uses it.</summary>
        public static void RegisterGraph(ulong id, byte[] blob)
        {
            if (blob == null || blob.Length == 0) throw new ArgumentException("the lane graph is not cooked");
            Open();
            Handle.Complete();
            string text = Convert.ToBase64String(blob);
            var entry = Registry.graphs.Find(g => g.id == id);
            int r = Register(id, blob, Handle.Context, ref Handle.Api);
            if (r == AgesAbiH.AGES_ERR_STATE)
            {
                if (entry != null && entry.blob == text) return; // already there
                AgesCore.Check(Handle.Api.graph_unregister(Handle.Context, id), "graph_unregister (destroy the worlds using the graph first)");
                r = Register(id, blob, Handle.Context, ref Handle.Api);
            }
            AgesCore.Check(r, "graph_register");
            if (entry == null) Registry.graphs.Add(entry = new GraphEntry { id = id });
            entry.blob = text;
            SaveRegistry();
        }

        public static void RegisterAgentType(ulong id, AgesCrowdAgentType type)
        {
            Open();
            Handle.Complete();
            AgesCore.Check(Handle.Api.agent_type_register(Handle.Context, id, &type), "agent_type_register");
            var entry = Registry.types.Find(t => t.id == id);
            if (entry == null) Registry.types.Add(entry = new TypeEntry { id = id });
            entry.data = Convert.ToBase64String(Bytes(type));
            SaveRegistry();
        }

        public static AgesCrowdAgentType DefaultAgentType()
        {
            Open();
            AgesCrowdAgentType t;
            AgesCore.Check(Handle.Api.default_agent_type(Handle.Context, &t), "default_agent_type");
            return t;
        }

        public static AgesCrowdLodParams DefaultLodParams()
        {
            Open();
            AgesCrowdLodParams p;
            AgesCore.Check(Handle.Api.default_lod_params(Handle.Context, &p), "default_lod_params");
            return p;
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesCrowdApi api)
        {
            fixed (byte* p = blob) return api.graph_register(ctx, id, p, (ulong)blob.Length);
        }

        static byte[] Bytes(AgesCrowdAgentType type)
        {
            var bytes = new byte[sizeof(AgesCrowdAgentType)];
            Marshal.Copy((IntPtr)(&type), bytes, 0, bytes.Length);
            return bytes;
        }

        // ---- cooking ------------------------------------------------------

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

        /// <summary>Cooks lane shapes into a graph blob. The same input gives the same bytes.</summary>
        public static byte[] Cook(AgesCrowdLaneDesc[] lanes, AgesCrowdLaneProfile[] profiles, AgesCrowdShape[] shapes,
                                  AgesCrowdShapePoint[] points, float tolerance, float snapDistance, float snapAngle)
        {
            Open();
            Handle.Complete();
            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                fixed (AgesCrowdLaneDesc* l = lanes)
                fixed (AgesCrowdLaneProfile* pr = profiles)
                fixed (AgesCrowdShape* s = shapes)
                fixed (AgesCrowdShapePoint* pt = points)
                {
                    var desc = new AgesCrowdGraphDesc
                    {
                        size = (uint)sizeof(AgesCrowdGraphDesc),
                        version = AgesCrowdH.AGES_CROWD_GRAPH_DESC_VERSION,
                        lanes = l, profiles = pr, shapes = s, points = pt,
                        lane_count = (uint)lanes.Length, profile_count = (uint)profiles.Length,
                        shape_count = (uint)shapes.Length, point_count = (uint)points.Length,
                        tessellation_tolerance = tolerance, snap_distance = snapDistance, snap_angle = snapAngle,
                    };
                    AgesCore.Check(Handle.Api.graph_build(Handle.Context, &desc, &writer), "graph_build");
                }
                return stream.ToArray();
            }
            finally
            {
                pin.Free();
                AgesHost.DrainLog(); // the library names the bad element in the log
            }
        }

        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 Vec(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesCrowdApi table = *(AgesCrowdApi*)api;
                foreach (var g in Registry.graphs)
                {
                    int r = Register(g.id, Convert.FromBase64String(g.blob), ctx, ref table);
                    if (r < 0) return Fail($"graph {g.id}", r);
                }
                foreach (var t in Registry.types)
                {
                    byte[] bytes = Convert.FromBase64String(t.data);
                    if (bytes.Length != sizeof(AgesCrowdAgentType)) return Fail($"agent type {t.id}", AgesAbiH.AGES_ERR_VERSION);
                    int r;
                    fixed (byte* p = bytes) r = table.agent_type_register(ctx, t.id, (AgesCrowdAgentType*)p);
                    if (r < 0) return Fail($"agent type {t.id}", r);
                }
                return true;
            }

            static bool Fail(string what, int r)
            {
                Debug.LogWarning($"[ages] crowd {what} did not register into the new image: {AgesCore.ResultName(r)}");
                return false;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
