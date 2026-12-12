// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// The banks registered with the library, shared by the worlds that use them,
    /// and registered again in a new image before its state is loaded.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AudioModBanks : IHotSwapParticipant
    {
        sealed class Entry
        {
            public CookedBank cooked;
            public int users;
        }

        static readonly AudioModBanks s_Instance = new AudioModBanks();
        static readonly Dictionary<uint, Entry> s_Banks = new Dictionary<uint, Entry>();

        /// <summary>Raised after a committed swap, when worlds and their state are back.</summary>
        public static event Action Swapped;

        public string SystemName => AudioModSystem.Name;

        public static CookedBank Acquire(ModulationBank asset)
        {
            uint id = ModulationBank.IdOf(asset);
            if (!s_Banks.TryGetValue(id, out var entry))
            {
                var cooked = CookedBank.Cook(asset);
                foreach (var error in cooked.Errors) Debug.LogError(error, asset);
                var handle = AudioModSystem.Handle;
                fixed (AgesAmApi* api = &handle.Api)
                    AgesCore.Check(cooked.Register(handle.Context, api, id), $"bank_register({asset.name})");
                s_Banks[id] = entry = new Entry { cooked = cooked };
                HotSwap.Add(s_Instance);
            }
            entry.users++;
            return entry.cooked;
        }

        public static void Release(ModulationBank asset)
        {
            uint id = ModulationBank.IdOf(asset);
            if (!s_Banks.TryGetValue(id, out var entry) || --entry.users > 0) return;
            s_Banks.Remove(id);
            var handle = AudioModSystem.Handle;
            if (handle.IsAttached) handle.Api.bank_unregister(handle.Context, id);
        }

        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api)
        {
            foreach (var pair in s_Banks)
                if (pair.Value.cooked.Register(ctx, (AgesAmApi*)api, pair.Key) < 0)
                    return false;
            return true;
        }

        void IHotSwapParticipant.OnSwapped(in AgesSwapReport report) => Swapped?.Invoke();
    }
}
