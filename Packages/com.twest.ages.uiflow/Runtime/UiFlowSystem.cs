// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.UiFlow
{
    /// <summary>The shared slot the system handle keeps its function table in.</summary>
    public static class UiFlowShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesUiflowApi>> Slot = SharedStatic<ApiSlot<AgesUiflowApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The uiflow library: its handle and the catalogs registered with it. Catalogs
    /// are not in the state blob, so they are registered again into every new image.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class UiFlowSystem
    {
        public const string Name = "uiflow";

        static SystemHandle<AgesUiflowApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Catalogs = new Dictionary<ulong, byte[]>();

        public static SystemHandle<AgesUiflowApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesUiflowApi>(Name, "com.twest.ages.uiflow",
                        AgesUiflowH.AGES_UIFLOW_API_MAJOR, UiFlowShared.Slot);
                    HotSwap.Add(new Catalogs());
                }
                return s_Handle;
            }
        }

        public static void RegisterCatalog(ulong id, byte[] blob)
        {
            Handle.Open();
            Handle.Complete();
            AgesCore.Check(Register(id, blob, Handle.Context, ref Handle.Api), "catalog_register");
            s_Catalogs[id] = blob;
        }

        static int Register(ulong id, byte[] blob, void* ctx, ref AgesUiflowApi api)
        {
            fixed (byte* p = blob)
                return api.catalog_register(ctx, id, new AgesCview { data = p, count = (ulong)blob.Length, stride = 1 });
        }

        sealed class Catalogs : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesUiflowApi table = *(AgesUiflowApi*)api;
                foreach (var catalog in s_Catalogs)
                {
                    int r = Register(catalog.Key, catalog.Value, ctx, ref table);
                    if (r < 0)
                    {
                        Debug.LogWarning($"[ages] uiflow catalog {catalog.Key} did not register into the new image: {AgesCore.ResultName(r)}");
                        return false;
                    }
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
