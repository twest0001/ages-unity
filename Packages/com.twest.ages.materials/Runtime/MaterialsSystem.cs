// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>What Burst jobs read to call ages_materials.</summary>
    public static class MaterialsShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesMaterialsApi>> Slot =
            SharedStatic<ApiSlot<AgesMaterialsApi>>.GetOrCreate<Key>();
    }

    /// <summary>A host asset the library knows by id. Sent again into a new image on hot-swap.</summary>
    public unsafe interface IMaterialDocument
    {
        uint Id { get; }
        /// <summary>Calls the library's *_set; returns its ages_result.</summary>
        int Send(AgesMaterialsApi* api, void* ctx);
    }

    /// <summary>The "materials" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class MaterialsSystem
    {
        public const string Name = "materials";
        public const string Package = "com.twest.ages.materials";

        static SystemHandle<AgesMaterialsApi> s_Handle;
        static bool s_Participating;
        // In registration order, so a re-registration repeats it.
        static readonly List<IMaterialDocument> s_Documents = new List<IMaterialDocument>();

        public static SystemHandle<AgesMaterialsApi> Handle => s_Handle ??=
            new SystemHandle<AgesMaterialsApi>(Name, Package, AgesMaterialsH.AGES_MAT_API_MAJOR, MaterialsShared.Slot);

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>The library's table and context, opening it on first use.</summary>
        public static bool TryGet(out AgesMaterialsApi api, out void* ctx)
        {
            api = default;
            ctx = null;
            try
            {
                var handle = Handle;
                handle.Open();
                if (!s_Participating)
                {
                    HotSwap.Add(new Participant());
                    s_Participating = true;
                }
                api = handle.Api;
                ctx = handle.Context;
                return true;
            }
            catch (Exception e)
            {
                Debug.LogError($"[ages:materials] cannot use the materials library: {e.Message}");
                return false;
            }
        }

        /// <summary>Registers (or updates) a document.</summary>
        public static bool Register(IMaterialDocument document)
        {
            if (document == null || document.Id == 0 || !TryGet(out var api, out var ctx)) return false;
            int r = document.Send(&api, ctx);
            if (r < 0)
            {
                Debug.LogError($"[ages:materials] document {document.Id:x8} rejected: {AgesCore.ResultName(r)}",
                               document as UnityEngine.Object);
                return false;
            }
            if (!s_Documents.Contains(document)) s_Documents.Add(document);
            return true;
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                foreach (var document in s_Documents)
                {
                    if (document is UnityEngine.Object o && o == null) continue; // destroyed
                    if (document.Send((AgesMaterialsApi*)api, ctx) < 0) return false;
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) => MaterialsRuntime.UploadAll();
        }
    }
}
