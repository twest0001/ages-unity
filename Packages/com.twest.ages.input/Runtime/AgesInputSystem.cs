// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.LowLevel;

namespace Ages.InputMapping
{
    public static class InputShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesInputApi>> Slot = SharedStatic<ApiSlot<AgesInputApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The input system: its handle, the keys and assets registered with the library,
    /// and the one update per frame, run right after the Input System has updated and
    /// before any script. Main thread only.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class AgesInputSystem
    {
        public const string Name = "input";

        static SystemHandle<AgesInputApi> s_Handle;
        static readonly Dictionary<uint, AgesInputAction> s_Actions = new Dictionary<uint, AgesInputAction>();
        static readonly Dictionary<uint, AgesInputContext> s_Contexts = new Dictionary<uint, AgesInputContext>();
        static readonly Dictionary<uint, byte[]> s_ActionBlobs = new Dictionary<uint, byte[]>();
        static readonly Dictionary<uint, byte[]> s_ContextBlobs = new Dictionary<uint, byte[]>();
        static readonly List<AgesPlayerInput> s_Players = new List<AgesPlayerInput>();
        static readonly List<AgesPlayerInput> s_Tick = new List<AgesPlayerInput>();
        static AgesInputEvent[] s_Events = new AgesInputEvent[64];
        static bool s_KeysRegistered, s_Hooked;

        public static IReadOnlyList<AgesPlayerInput> Players => s_Players;

        public static SystemHandle<AgesInputApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesInputApi>(Name, "com.twest.ages.input", AgesInputH.AGES_INPUT_API_MAJOR, InputShared.Slot);
                    s_Handle.Closed += Forget;
                    HotSwap.Add(new Assets());
                }
                return s_Handle;
            }
        }

        public static void Open()
        {
            Handle.Open();
            if (!s_KeysRegistered)
            {
                AgesCore.Check(RegisterKeys(Handle.Context, ref Handle.Api), "keys_register");
                s_KeysRegistered = true;
            }
            if (!s_Hooked)
            {
                InputSystem.onAfterUpdate += OnAfterUpdate;
                Application.focusChanged += OnFocusChanged;
                s_Hooked = true;
            }
        }

        public static AgesInputAction ActionOf(uint id) => s_Actions.TryGetValue(id, out var a) ? a : null;
        public static AgesInputContext ContextOf(uint id) => s_Contexts.TryGetValue(id, out var c) ? c : null;

        public static void Register(AgesInputAction action)
        {
            Open();
            var blob = action.Cook();
            s_Actions[action.Id] = action;
            if (s_ActionBlobs.TryGetValue(action.Id, out var old) && Same(old, blob)) return;
            Handle.Complete();
            fixed (byte* p = blob)
                AgesCore.Check(Handle.Api.action_register(Handle.Context, action.Id, p, (ulong)blob.Length), $"action_register({action.name})");
            s_ActionBlobs[action.Id] = blob;
        }

        public static void Register(AgesInputContext context)
        {
            foreach (var a in context.Actions())
                Register(a);
            Open();
            var blob = context.Cook();
            s_Contexts[context.Id] = context;
            if (s_ContextBlobs.TryGetValue(context.Id, out var old) && Same(old, blob)) return;
            Handle.Complete();
            fixed (byte* p = blob)
                AgesCore.Check(Handle.Api.context_register(Handle.Context, context.Id, p, (ulong)blob.Length), $"context_register({context.name})");
            s_ContextBlobs[context.Id] = blob;
        }

        /// <summary>An asset was edited while registered: cook and register it again.</summary>
        internal static void AssetChanged(ScriptableObject asset)
        {
            if (s_Handle == null || !s_Handle.IsAttached) return;
            try
            {
                if (asset is AgesInputAction a && s_ActionBlobs.ContainsKey(a.Id)) Register(a);
                else if (asset is AgesInputContext c && s_ContextBlobs.ContainsKey(c.Id)) Register(c);
                foreach (var p in s_Players) p.KeysChanged();
            }
            catch (AgesException e) { Debug.LogWarning($"[ages] input: {asset.name} not updated: {e.Message}", asset); }
        }

        internal static void Add(AgesPlayerInput p)
        {
            if (!s_Players.Contains(p)) s_Players.Add(p);
        }

        internal static void Remove(AgesPlayerInput p) => s_Players.Remove(p);

        /// <summary>One frame: read devices, evaluate, raise events. Called by the Input System hook.</summary>
        public static void Tick(float unscaledDeltaTime)
        {
            if (s_Players.Count == 0 || s_Handle == null || !s_Handle.IsAttached) return;
            s_Handle.Complete();
            s_Tick.Clear();
            s_Tick.AddRange(s_Players);
            foreach (var p in s_Tick) p.Feed();
            AgesCore.Check(s_Handle.Api.update(s_Handle.Context, Mathf.Max(0, unscaledDeltaTime)), "input update");
            Dispatch();
            foreach (var p in s_Tick)
                if (p != null) p.AfterTick();
            AgesHost.DrainLog();
        }

        static void Dispatch()
        {
            uint count = 0;
            int r;
            fixed (AgesInputEvent* e = s_Events)
                r = s_Handle.Api.events(s_Handle.Context, e, (uint)s_Events.Length, &count);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                s_Events = new AgesInputEvent[Mathf.NextPowerOfTwo((int)count)];
                fixed (AgesInputEvent* e = s_Events)
                    r = s_Handle.Api.events(s_Handle.Context, e, (uint)s_Events.Length, &count);
            }
            AgesCore.Check(r, "input events");
            for (int i = 0; i < count; i++)
            {
                var ev = s_Events[i];
                foreach (var p in s_Tick)
                    if (p != null && p.Handle.id == ev.player.id)
                    {
                        // A callback that throws must not lose the other events.
                        try { p.Raise(ev); }
                        catch (Exception x) { Debug.LogException(x, p); }
                        break;
                    }
            }
        }

        static void OnAfterUpdate()
        {
            if (!Application.isPlaying) return;
            var type = InputState.currentUpdateType;
            if (type == InputUpdateType.Dynamic || type == InputUpdateType.Manual) Tick(Time.unscaledDeltaTime);
            else if (type == InputUpdateType.Fixed) Tick(Time.fixedUnscaledDeltaTime);
        }

        static void OnFocusChanged(bool focused)
        {
            if (focused) return;
            foreach (var p in s_Players) p.Flush();
        }

        static bool Same(byte[] a, byte[] b)
        {
            if (a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++)
                if (a[i] != b[i]) return false;
            return true;
        }

        static void Forget()
        {
            s_ActionBlobs.Clear();
            s_ContextBlobs.Clear();
            s_KeysRegistered = false;
        }

        static int RegisterKeys(void* ctx, ref AgesInputApi api)
        {
            var keys = new AgesInputKeyDesc[InputKeys.All.Count];
            for (int i = 0; i < keys.Length; i++)
            {
                var k = InputKeys.All[i];
                keys[i] = new AgesInputKeyDesc { id = k.Id, value_type = (int)k.ValueType, flags = k.Flags };
            }
            fixed (AgesInputKeyDesc* p = keys)
                return api.keys_register(ctx, p, (uint)keys.Length);
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before a queued swap touches it.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesInputApi table = *(AgesInputApi*)api;
                if (RegisterKeys(ctx, ref table) < 0) return false;
                // Actions first: a context may only name registered ones.
                foreach (var a in s_ActionBlobs)
                    fixed (byte* p = a.Value)
                        if (table.action_register(ctx, a.Key, p, (ulong)a.Value.Length) < 0) return false;
                foreach (var c in s_ContextBlobs)
                    fixed (byte* p = c.Value)
                        if (table.context_register(ctx, c.Key, p, (ulong)c.Value.Length) < 0) return false;
                return true;
            }

            public void OnSwapped(in AgesSwapReport report)
            {
                foreach (var p in s_Players) p.AfterSwap();
            }
        }
    }
}
