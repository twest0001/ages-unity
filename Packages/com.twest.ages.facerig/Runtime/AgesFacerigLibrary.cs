// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;

namespace Ages.Facerig
{
    /// <summary>Only the shared slot, so a Burst job can reach it without running <see cref="AgesFacerigLibrary"/>'s static constructor.</summary>
    public static class AgesFacerigSlot
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<AgesFacerigApi>> Slot = SharedStatic<ApiSlot<AgesFacerigApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The ages_facerig library: its handle, the function table jobs read, and the
    /// registered rigs (kept so a hot swap can register them again). Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded library does
    public static unsafe class AgesFacerigLibrary
    {
        /// <summary>The function table slot. Burst jobs read <see cref="AgesFacerigSlot.Slot"/>: this class has managed statics.</summary>
        public static SharedStatic<ApiSlot<AgesFacerigApi>> Slot => AgesFacerigSlot.Slot;
        static SystemHandle<AgesFacerigApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Rigs = new Dictionary<ulong, byte[]>();

        /// <summary>Counts library closes: instances made before one are gone.</summary>
        public static int Epoch { get; private set; }

        public static SystemHandle<AgesFacerigApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesFacerigApi>(AgesFacerigH.AGES_FACERIG_SYSTEM_NAME, "com.twest.ages.facerig",
                        AgesFacerigH.AGES_FACERIG_API_MAJOR, Slot);
                    s_Handle.Closed += () => { s_Rigs.Clear(); Epoch++; };
                    HotSwap.Add(new Participant());
                }
                if (!s_Handle.IsAttached) s_Handle.Open();
                else if (Slot.Data.ctx == default) s_Handle.Refresh();
                return s_Handle;
            }
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => AgesFacerigH.AGES_FACERIG_SYSTEM_NAME;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesFacerigApi*)api;
                foreach (var rig in s_Rigs)
                    fixed (byte* data = rig.Value)
                        if (table->asset_register(ctx, rig.Key, data, (ulong)rig.Value.Length, 0) < 0) return false;
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }

        /// <summary>Stable id of a cooked blob: FNV-1a 64 of its bytes. Equal ids mean equal rigs.</summary>
        public static ulong IdOf(byte[] blob)
        {
            ulong h = 14695981039346656037UL;
            foreach (byte b in blob) h = unchecked((h ^ b) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        /// <summary>True while this domain has the rig registered with the open library.</summary>
        public static bool IsRegistered(ulong id) => s_Rigs.ContainsKey(id);

        /// <summary>Registers the blob once; returns its id.</summary>
        public static ulong Register(byte[] blob)
        {
            if (blob == null || blob.Length == 0) throw new ArgumentException("empty face rig blob", nameof(blob));
            var handle = Handle;
            ulong id = IdOf(blob);
            if (s_Rigs.ContainsKey(id)) return id;
            handle.Complete();
            int r;
            fixed (byte* data = blob)
                r = handle.Api.asset_register(handle.Context, id, data, (ulong)blob.Length, 0);
            // The library outlives a domain reload, so the rig may already be there.
            if (r == AgesAbiH.AGES_ERR_STATE)
            {
                var info = new AgesFacerigRigInfo { size = (uint)sizeof(AgesFacerigRigInfo), version = AgesFacerigH.AGES_FACERIG_RIG_INFO_VERSION };
                if (handle.Api.rig_info(handle.Context, id, &info) >= 0) r = AgesAbiH.AGES_OK;
            }
            AgesHost.DrainLog();
            AgesCore.Check(r, "face rig asset_register");
            s_Rigs[id] = blob;
            return id;
        }

        public static AgesFacerigRigInfo Info(ulong id)
        {
            var handle = Handle;
            var info = new AgesFacerigRigInfo { size = (uint)sizeof(AgesFacerigRigInfo), version = AgesFacerigH.AGES_FACERIG_RIG_INFO_VERSION };
            AgesCore.Check(handle.Api.rig_info(handle.Context, id, &info), "face rig rig_info");
            return info;
        }

        public static string[] Names(ulong id, int kind, uint count)
        {
            var handle = Handle;
            var names = new string[count];
            byte* buffer = stackalloc byte[256];
            for (uint i = 0; i < count; i++)
            {
                AgesCore.Check(handle.Api.rig_name(handle.Context, id, kind, i, buffer, 256), "face rig rig_name");
                names[i] = AgesCore.FromUtf8(buffer, 256);
            }
            return names;
        }

        public static AgesTransform[] Neutral(ulong id, uint jointCount)
        {
            var handle = Handle;
            var result = new AgesTransform[jointCount];
            fixed (AgesTransform* p = result)
                AgesCore.Check(handle.Api.rig_joint_neutral(handle.Context, id, p, jointCount), "face rig rig_joint_neutral");
            return result;
        }

        public static int[] Parents(ulong id, uint jointCount)
        {
            var handle = Handle;
            var result = new int[jointCount];
            fixed (int* p = result)
                AgesCore.Check(handle.Api.rig_joint_parents(handle.Context, id, p, jointCount), "face rig rig_joint_parents");
            return result;
        }

        public static ushort[] LodIndices(ulong id, int kind, uint lod, uint capacity)
        {
            var handle = Handle;
            var result = new ushort[capacity];
            uint count = 0;
            fixed (ushort* p = result)
                AgesCore.Check(handle.Api.rig_lod_indices(handle.Context, id, kind, lod, p, capacity, &count), "face rig rig_lod_indices");
            Array.Resize(ref result, (int)count);
            return result;
        }
    }
}
