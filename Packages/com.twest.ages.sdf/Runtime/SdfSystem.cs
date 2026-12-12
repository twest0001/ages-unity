// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Sdf
{
    /// <summary>What Burst jobs read to call ages_sdf.</summary>
    public static class SdfShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesSdfApi>> Slot = SharedStatic<ApiSlot<AgesSdfApi>>.GetOrCreate<Key>();
    }

    /// <summary>The "sdf" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class SdfSystem
    {
        public const string Name = "sdf";
        public const string Package = "com.twest.ages.sdf";

        static SystemHandle<AgesSdfApi> s_Handle;
        static uint s_CheckedGeneration;
        static bool s_LayoutOk;
        static string s_Error;

        public static SystemHandle<AgesSdfApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesSdfApi>(Name, Package, AgesSdfH.AGES_SDF_API_MAJOR, SdfShared.Slot);
                    s_Handle.Closed += () =>
                    {
                        s_CheckedGeneration = 0;
                        s_Meshes.Clear();
                    };
                    HotSwap.Add(new Assets());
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
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        // The library keeps no mesh data in its state: the host owns the blobs and
        // registers them again into every new image (ARCHITECTURE section 3).
        struct Registered
        {
            public byte[] blob;
            public int uses;
        }

        static readonly Dictionary<ulong, Registered> s_Meshes = new Dictionary<ulong, Registered>();

        /// <summary>
        /// Registers a baked blob, or counts another use of it, under an id made from
        /// its bytes. Main thread, with the library open. Returns an ages_result.
        /// </summary>
        public static int AcquireMesh(byte[] blob, out AgesSdfMesh mesh)
        {
            mesh = new AgesSdfMesh { id = HashBytes(blob) };
            if (!s_Meshes.TryGetValue(mesh.id, out var entry))
            {
                int r = Register(mesh, blob, Handle.Context, ref Handle.Api);
                // STATE: these bytes are already registered under their own hash.
                if (r != AgesAbiH.AGES_OK && r != AgesAbiH.AGES_ERR_STATE) return r;
                entry.blob = blob;
            }
            ++entry.uses;
            s_Meshes[mesh.id] = entry;
            return AgesAbiH.AGES_OK;
        }

        /// <summary>Drops one use; the mesh is released with the last. Destroy its instances first.</summary>
        public static void ReleaseMesh(AgesSdfMesh mesh)
        {
            if (!s_Meshes.TryGetValue(mesh.id, out var entry)) return;
            // Still used inside the library: kept, so that a swap registers it again.
            if (--entry.uses <= 0 && Handle.IsAttached && Handle.Api.mesh_release(Handle.Context, mesh) == AgesAbiH.AGES_OK)
                s_Meshes.Remove(mesh.id);
            else
                s_Meshes[mesh.id] = entry;
        }

        // FNV-1a 64; 0 is not a valid id.
        static ulong HashBytes(byte[] bytes)
        {
            ulong h = 14695981039346656037UL;
            foreach (byte b in bytes) h = unchecked((h ^ b) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        static int Register(AgesSdfMesh mesh, byte[] blob, void* ctx, ref AgesSdfApi api)
        {
            fixed (byte* data = blob)
            {
                var view = new AgesCview { data = data, count = (ulong)blob.Length, stride = 1 };
                return api.mesh_register(ctx, mesh, &view);
            }
        }

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesSdfApi table = *(AgesSdfApi*)api;
                foreach (var pair in s_Meshes)
                {
                    int r = Register(new AgesSdfMesh { id = pair.Key }, pair.Value.blob, ctx, ref table);
                    if (r == AgesAbiH.AGES_OK) continue;
                    Debug.LogWarning($"[ages:sdf] mesh {pair.Key:x16} did not register into the new image: {AgesCore.ResultName(r)}");
                    return false;
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

        /// <summary>
        /// Opens the library on first use. False (with <see cref="Error"/> set and logged once)
        /// when it cannot be loaded or its GPU layout differs from this binding's.
        /// </summary>
        public static bool TryOpen()
        {
            try
            {
                var handle = Handle;
                handle.Open();
                if (handle.Generation != s_CheckedGeneration)
                {
                    long layout = 0;
                    fixed (byte* key = AgesCore.Utf8("gpu_layout"))
                        AgesCore.Check(handle.Desc->query(handle.Context, key, &layout), "query(gpu_layout)");
                    s_CheckedGeneration = handle.Generation;
                    s_LayoutOk = layout == sizeof(AgesSdfGpuConstants);
                    s_Error = s_LayoutOk ? null
                        : $"ages_sdf uses a {layout}-byte constant block, this package was built for {sizeof(AgesSdfGpuConstants)}. Update both together.";
                    if (!s_LayoutOk) Debug.LogError("[ages:sdf] " + s_Error);
                }
                return s_LayoutOk;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message)
                {
                    s_Error = e.Message;
                    Debug.LogError($"[ages:sdf] cannot use the sdf library: {e.Message}");
                }
                return false;
            }
        }
    }
}
