// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Custom
{
    /// <summary>What jobs read to call ages_custom.</summary>
    public static class CustomShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesCustomApi>> Slot = SharedStatic<ApiSlot<AgesCustomApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The runtime library: its handle and the models registered with it. A model's asset id is
    /// its content hash, so identical compiled bytes share one registration. Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class CustomLibrary
    {
        public const string Name = "custom";
        public const string PackageName = "com.twest.ages.custom";

        static SystemHandle<AgesCustomApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Models = new Dictionary<ulong, byte[]>();

        /// <summary>Raised after a hot-swap: build handles are invalid; instances moved across.</summary>
        public static event Action BuildsLost;

        /// <summary>Raised after an unload: every instance and build handle is invalid.</summary>
        public static event Action Unloaded;

        public static SystemHandle<AgesCustomApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesCustomApi>(Name, PackageName, AgesCustomH.AGES_CUSTOM_API_MAJOR, CustomShared.Slot);
                    s_Handle.Closed += OnClosed;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

        /// <summary>Opens the library, or returns false with a message to show. Never throws.</summary>
        public static bool TryOpen(out string error)
        {
            try
            {
                Handle.Open();
                error = null;
                return true;
            }
            catch (Exception e)
            {
                error = e.Message;
                return false;
            }
        }

        /// <summary>Registers a model once and returns its asset id.</summary>
        public static ulong Register(byte[] blob)
        {
            if (blob == null || blob.Length == 0) throw new ArgumentException("the model has no compiled data");
            var h = Handle;
            h.Open();
            ulong id = Hash(blob);
            if (s_Models.ContainsKey(id)) return id;
            h.Complete();
            RegisterWith(h.Context, (AgesCustomApi*)null, id, blob);
            s_Models[id] = blob;
            return id;
        }

        static void RegisterWith(void* ctx, AgesCustomApi* api, ulong id, byte[] blob)
        {
            var register = api != null ? api->model_register : Handle.Api.model_register;
            fixed (byte* p = blob)
            {
                int r = register(ctx, id, p, (ulong)blob.Length, 0u);
                AgesHost.DrainLog();
                AgesCore.Check(r, "ages_custom model_register");
            }
        }

        /// <summary>FNV-1a over the blob; 0 is reserved for "no asset".</summary>
        static ulong Hash(byte[] blob)
        {
            ulong h = 14695981039346656037UL;
            foreach (byte b in blob) h = unchecked((h ^ b) * 1099511628211UL);
            return h == 0 ? 1UL : h;
        }

        static void OnClosed()
        {
            s_Models.Clear();
            Unloaded?.Invoke();
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                try
                {
                    foreach (var pair in s_Models) RegisterWith(ctx, (AgesCustomApi*)api, pair.Key, pair.Value);
                    return true;
                }
                catch (Exception e)
                {
                    Debug.LogException(e);
                    return false;
                }
            }

            // Instances move across in the state blob; builds do not (DESIGN section 5).
            public void OnSwapped(in AgesSwapReport report) => BuildsLost?.Invoke();
        }
    }
}
