// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.InputMapping
{
    public enum InputPhase { Started, Ongoing, Triggered, Canceled, Completed }

    /// <summary>What a callback is told about one action event.</summary>
    public readonly struct InputActionContext
    {
        public readonly AgesPlayerInput Player;
        public readonly AgesInputAction Action;
        public readonly InputPhase Phase;
        public readonly Vector3 Value;
        /// <summary>Seconds ongoing or triggered; seconds triggered.</summary>
        public readonly float Elapsed, TriggeredSeconds;

        public InputActionContext(AgesPlayerInput player, AgesInputAction action, InputPhase phase, Vector3 value,
            float elapsed, float triggered)
        {
            Player = player;
            Action = action;
            Phase = phase;
            Value = value;
            Elapsed = elapsed;
            TriggeredSeconds = triggered;
        }

        public bool Bool => Value != Vector3.zero;
        public float Float => Value.x;
        public Vector2 Vector2 => Value;
    }

    [Serializable] public class InputActionUnityEvent : UnityEvent<InputActionContext> { }

    [Serializable]
    public class InputActionBinding
    {
        [Tooltip("Action whose events call the handlers below.")]
        public AgesInputAction action;
        [Tooltip("Which phase of the action calls the handlers: started, ongoing, triggered, canceled or completed.")]
        public InputPhase phase = InputPhase.Triggered;
        [Tooltip("Handlers called with the action's context when the chosen phase happens.")]
        public InputActionUnityEvent onEvent = new InputActionUnityEvent();
    }

    [Serializable]
    public struct InputContextEntry
    {
        [Tooltip("Mapping context to add to the player.")]
        public AgesInputContext context;
        [Tooltip("Contexts with a higher priority get the keys first.")]
        public int priority;
    }

    /// <summary>One local player: mapping contexts, devices, action events and key remapping.</summary>
    [AddComponentMenu("AGES/Input Mapping/Input Player")]
    [DisallowMultipleComponent]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.input/Editor/Icons/AgesInputComponent.png")]
    public sealed unsafe class AgesPlayerInput : MonoBehaviour
    {
        [Tooltip("Contexts added when the player is created")]
        [SerializeField] List<InputContextEntry> contexts = new List<InputContextEntry>();
        [Tooltip("Actions whose events are forwarded to UnityEvents.")]
        [SerializeField] List<InputActionBinding> bindings = new List<InputActionBinding>();
        [Tooltip("Camera whose field of view the FOV scaling modifier uses; empty = 80 degrees")]
        public Camera fovCamera;

        sealed class Applied
        {
            public AgesInputContext Context;
            public int Priority, Registrations;
        }

        readonly List<Applied> _applied = new List<Applied>();
        readonly InputDeviceReader _reader = new InputDeviceReader();
        readonly List<AgesInputKeyEvent> _events = new List<AgesInputKeyEvent>();
        AgesInputKeyEvent[] _submit = new AgesInputKeyEvent[32];
        string[] _mode = Array.Empty<string>();
        uint _profile;
        AgesInputPlayer _handle;
        bool _initialised, _keysDirty = true;

        /// <summary>Every action event of this player.</summary>
        public event Action<InputActionContext> ActionEvent;
        internal AgesInputRebinding Rebinding;

        public AgesInputPlayer Handle => _handle;
        public InputDeviceReader Reader => _reader;
        static ref AgesInputApi Api => ref AgesInputSystem.Handle.Api;
        static void* Ctx => AgesInputSystem.Handle.Context;
        bool Alive => _handle.id != 0;

        void OnEnable()
        {
            AgesInputSystem.Open();
            AgesInputSystem.Add(this);
            Create();
            if (_initialised) return;
            _initialised = true;
            foreach (var e in contexts)
                if (e.context != null) AddContext(e.context, e.priority);
        }

        void OnDisable()
        {
            AgesInputSystem.Remove(this);
            if (Alive && AgesInputSystem.Handle.IsAttached)
                Api.player_destroy(Ctx, _handle);
            _handle = default;
        }

        // A new library player carrying what this component has applied so far.
        void Create()
        {
            AgesInputPlayer h;
            AgesInputSystem.Handle.Complete();
            AgesCore.Check(Api.player_create(Ctx, &h), "player_create");
            _handle = h;
            foreach (var a in _applied)
            {
                AgesInputSystem.Register(a.Context);
                for (int i = 0; i < a.Registrations; i++)
                    AgesCore.Check(Api.player_add_context(Ctx, _handle, a.Context.Id, a.Priority, 0), "player_add_context");
            }
            if (_mode.Length > 0) SetInputMode(_mode);
            if (_profile != 0) AgesCore.Check(Api.profile_set(Ctx, _handle, _profile), "profile_set");
            _reader.Reset();
            _keysDirty = true;
        }

        internal void AfterSwap()
        {
            // With state in the swap the handle survives; without it, start over.
            uint count;
            if (Api.action_states(Ctx, _handle, null, 0, &count) == AgesAbiH.AGES_ERR_INVALID_HANDLE) Create();
        }

        // ---- contexts -------------------------------------------------------

        public void AddContext(AgesInputContext context, int priority = 0, bool keepHeldKeys = false, bool flush = false)
        {
            if (context == null) throw new ArgumentNullException(nameof(context));
            var entry = _applied.Find(a => a.Context == context);
            if (Alive)
            {
                AgesInputSystem.Register(context);
                uint flags = (keepHeldKeys ? 1u : 0) | (flush ? 2u : 0);
                AgesCore.Check(Api.player_add_context(Ctx, _handle, context.Id, priority, flags), "player_add_context");
            }
            if (entry == null) _applied.Add(new Applied { Context = context, Priority = priority, Registrations = 1 });
            else if (context.countRegistrations) entry.Registrations++;
            else entry.Priority = priority;
            _keysDirty = true;
        }

        public bool RemoveContext(AgesInputContext context)
        {
            int i = _applied.FindIndex(a => a.Context == context);
            if (i < 0) return false;
            if (Alive) AgesCore.Check(Api.player_remove_context(Ctx, _handle, context.Id, 0), "player_remove_context");
            if (!context.countRegistrations || --_applied[i].Registrations <= 0) _applied.RemoveAt(i);
            _keysDirty = true;
            return true;
        }

        public void ClearContexts()
        {
            if (Alive) AgesCore.Check(Api.player_clear_contexts(Ctx, _handle), "player_clear_contexts");
            _applied.Clear();
            _keysDirty = true;
        }

        public bool HasContext(AgesInputContext context) => _applied.Exists(a => a.Context == context);

        /// <summary>Gameplay tag names describing what the game is doing ("Mode.Menu").</summary>
        public void SetInputMode(params string[] tags)
        {
            _mode = (string[])(tags ?? Array.Empty<string>()).Clone();
            if (!Alive) return;
            var explicitIds = new List<uint>();
            var expanded = new List<uint>();
            foreach (var tag in _mode)
            {
                explicitIds.Add(AgesCore.NameId(tag));
                for (var t = tag; t.Length > 0; t = t.Substring(0, Mathf.Max(0, t.LastIndexOf('.'))))
                {
                    uint id = AgesCore.NameId(t);
                    if (!expanded.Contains(id)) expanded.Add(id);
                }
            }
            var a = explicitIds.ToArray();
            var b = expanded.ToArray();
            fixed (uint* pa = a)
            fixed (uint* pb = b)
                AgesCore.Check(Api.player_set_mode(Ctx, _handle, pa, (uint)a.Length, pb, (uint)b.Length), "player_set_mode");
        }

        // ---- frame ----------------------------------------------------------

        internal void Feed()
        {
            if (!Alive) return;
            if (_keysDirty) UpdateKeys();

            float fov = 80f * Mathf.Deg2Rad;
            if (fovCamera != null)
                fov = Camera.VerticalToHorizontalFieldOfView(fovCamera.fieldOfView, fovCamera.aspect) * Mathf.Deg2Rad;
            var p = new AgesInputPlayerParams
            {
                size = (uint)sizeof(AgesInputPlayerParams), version = 1,
                fov = Mathf.Clamp(fov, 0.01f, 3.1f),
                time_dilation = Time.timeScale,
                flags = Time.timeScale == 0 ? 1u : 0u,
            };
            AgesCore.Check(Api.player_set_params(Ctx, _handle, &p), "player_set_params");

            _events.Clear();
            _reader.Read(_events);
            if (_events.Count == 0) return;
            if (_submit.Length < _events.Count) _submit = new AgesInputKeyEvent[Mathf.NextPowerOfTwo(_events.Count)];
            _events.CopyTo(_submit);
            fixed (AgesInputKeyEvent* e = _submit)
                AgesCore.Check(Api.player_submit(Ctx, _handle, e, (uint)_events.Count), "player_submit");
        }

        internal void AfterTick() => Rebinding?.Poll();

        /// <summary>Release every key, as when the application loses focus.</summary>
        public void Flush()
        {
            if (!Alive || !AgesInputSystem.Handle.IsAttached) return;
            AgesCore.Check(Api.player_flush(Ctx, _handle), "player_flush");
            _reader.Reset();
        }

        internal void KeysChanged() => _keysDirty = true;

        // Poll exactly the keys the applied contexts and overrides can use, so a key held
        // before its mapping applies is seen as held rather than pressed later.
        void UpdateKeys()
        {
            var ids = new HashSet<uint>();
            foreach (var a in _applied)
                foreach (var m in a.Context.AllMappings())
                    ids.Add(InputKeys.Id(m.key));
            foreach (var r in Remaps())
                ids.Add(r.key_id);
            if (ids.Contains(InputKeys.AnyId))
                foreach (var k in InputKeys.All)
                    if ((k.Flags & InputKeys.NotAny) == 0) ids.Add(k.Id);
            _reader.SetKeys(ids);
            _keysDirty = false;
        }

        internal void Raise(AgesInputEvent e)
        {
            var action = AgesInputSystem.ActionOf(e.action_id);
            if (action == null) return;
            uint bits = e.events;
            Vector3 value = new Vector3(e.value[0], e.value[1], e.value[2]);
            float elapsed = e.elapsed, triggered = e.triggered;
            // STARTED before TRIGGERED when both happened in one update.
            if ((bits & 2) != 0) Raise(action, InputPhase.Started, value, elapsed, triggered);
            if ((bits & 1) != 0) Raise(action, InputPhase.Triggered, value, elapsed, triggered);
            if ((bits & 4) != 0) Raise(action, InputPhase.Ongoing, value, elapsed, triggered);
            if ((bits & 8) != 0) Raise(action, InputPhase.Canceled, value, elapsed, triggered);
            if ((bits & 16) != 0) Raise(action, InputPhase.Completed, value, elapsed, triggered);
        }

        void Raise(AgesInputAction action, InputPhase phase, Vector3 value, float elapsed, float triggered)
        {
            var c = new InputActionContext(this, action, phase, value, elapsed, triggered);
            ActionEvent?.Invoke(c);
            foreach (var b in bindings)
                if (b.action == action && b.phase == phase) b.onEvent.Invoke(c);
        }

        // ---- reads and injection ---------------------------------------------

        bool TryGetState(AgesInputAction action, out AgesInputActionState state)
        {
            AgesInputActionState s = default;
            state = default;
            if (!Alive || action == null || Api.action_state(Ctx, _handle, action.Id, &s) < 0) return false;
            state = s;
            return true;
        }

        public Vector3 ReadVector3(AgesInputAction action) =>
            TryGetState(action, out var s) ? new Vector3(s.value[0], s.value[1], s.value[2]) : Vector3.zero;
        public Vector2 ReadVector2(AgesInputAction action) => ReadVector3(action);
        public float ReadFloat(AgesInputAction action) => ReadVector3(action).x;
        public bool ReadBool(AgesInputAction action) => ReadVector3(action) != Vector3.zero;

        /// <summary>The evaluated value whatever the trigger state: bool, float, Vector2 or Vector3.</summary>
        public T ReadValue<T>(AgesInputAction action) where T : struct
        {
            Vector3 v = ReadVector3(action);
            if (typeof(T) == typeof(Vector3)) return UnsafeUtility.As<Vector3, T>(ref v);
            if (typeof(T) == typeof(Vector2)) { Vector2 v2 = v; return UnsafeUtility.As<Vector2, T>(ref v2); }
            if (typeof(T) == typeof(float)) { float f = v.x; return UnsafeUtility.As<float, T>(ref f); }
            if (typeof(T) == typeof(bool)) { bool b = v != Vector3.zero; return UnsafeUtility.As<bool, T>(ref b); }
            throw new NotSupportedException($"ReadValue<{typeof(T).Name}>: use bool, float, Vector2 or Vector3");
        }

        public bool WasTriggered(AgesInputAction action) => TryGetState(action, out var s) && (s.events & 1) != 0;

        static AgesInputInjection Injection(AgesInputAction action, Vector3 value)
        {
            var i = new AgesInputInjection { action_id = action.Id };
            i.value[0] = value.x;
            i.value[1] = value.y;
            i.value[2] = value.z;
            return i;
        }

        /// <summary>Drive an action from code for the next update.</summary>
        public void Inject(AgesInputAction action, Vector3 value)
        {
            AgesInputSystem.Register(action);
            var i = Injection(action, value);
            AgesCore.Check(Api.inject(Ctx, _handle, &i, 1), "inject");
        }

        public void StartInjecting(AgesInputAction action, Vector3 value)
        {
            AgesInputSystem.Register(action);
            var i = Injection(action, value);
            AgesCore.Check(Api.inject_start(Ctx, _handle, &i), "inject_start");
        }

        public void StopInjecting(AgesInputAction action) => Api.inject_stop(Ctx, _handle, action.Id);

        // ---- remapping --------------------------------------------------------

        public void SetKeyProfile(string profile)
        {
            _profile = string.IsNullOrEmpty(profile) ? 0 : AgesCore.NameId(profile);
            if (Alive) AgesCore.Check(Api.profile_set(Ctx, _handle, _profile), "profile_set");
        }

        public uint KeyProfileId => _profile;

        static uint ClassOf(uint keyId) =>
            InputKeys.TryGet(keyId, out var k) ? k.Flags & (InputKeys.Gamepad | InputKeys.Touch | InputKeys.Gesture) : 0;

        /// <summary>Rebind one slot. An empty path unbinds it (give the slot's device class).</summary>
        public void SetRemap(string mappableName, int slot, string keyPath, uint deviceClass = 0)
        {
            uint key = InputKeys.Id(keyPath);
            var r = new AgesInputRemap
            {
                profile_id = _profile, name_id = AgesCore.NameId(mappableName), slot = slot,
                device_class = key != 0 ? ClassOf(key) : deviceClass, key_id = key,
            };
            AgesCore.Check(Api.remap_set(Ctx, _handle, &r), "remap_set");
            _keysDirty = true;
        }

        public bool ClearRemap(string mappableName, int slot, uint deviceClass = 0)
        {
            int r = Api.remap_clear(Ctx, _handle, _profile, AgesCore.NameId(mappableName), slot, deviceClass);
            _keysDirty = true;
            return r >= 0;
        }

        /// <summary>Back to the defaults: one row, or every row of the profile.</summary>
        public void ResetRemaps(string mappableName = null)
        {
            uint name = string.IsNullOrEmpty(mappableName) ? 0 : AgesCore.NameId(mappableName);
            AgesCore.Check(Api.remap_reset(Ctx, _handle, _profile, name), "remap_reset");
            _keysDirty = true;
        }

        public AgesInputRemap[] Remaps()
        {
            if (!Alive) return Array.Empty<AgesInputRemap>();
            uint n;
            Api.remaps(Ctx, _handle, null, 0, &n);
            var list = new AgesInputRemap[n];
            fixed (AgesInputRemap* p = list)
                if (n > 0) AgesCore.Check(Api.remaps(Ctx, _handle, p, n, &n), "remaps");
            return list;
        }

        public AgesInputMappingInfo[] Mappings()
        {
            if (!Alive) return Array.Empty<AgesInputMappingInfo>();
            uint n;
            Api.mappings(Ctx, _handle, null, 0, &n);
            var list = new AgesInputMappingInfo[n];
            fixed (AgesInputMappingInfo* p = list)
                if (n > 0) AgesCore.Check(Api.mappings(Ctx, _handle, p, n, &n), "mappings");
            return list;
        }

        /// <summary>What mapping this key to this action would collide with.</summary>
        public List<AgesInputIssue> QueryMapKey(AgesInputContext context, AgesInputAction action, string keyPath,
            out bool mappable, uint blockingMask = 63)
        {
            var buffer = new AgesInputIssue[64];
            uint n = 0;
            int ok = 0;
            fixed (AgesInputIssue* p = buffer)
            {
                int r = Api.query_map_key(Ctx, _handle, context.Id, action.Id, InputKeys.Id(keyPath), blockingMask,
                    p, (uint)buffer.Length, &n, &ok);
                if (r < 0 && r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "query_map_key");
            }
            mappable = ok != 0;
            var issues = new List<AgesInputIssue>();
            for (int i = 0; i < n && i < buffer.Length; i++) issues.Add(buffer[i]);
            return issues;
        }

        /// <summary>The overrides and key profile as bytes; keep them wherever the game saves.</summary>
        public byte[] SaveRemaps()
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
                AgesCore.Check(Api.remaps_save(Ctx, _handle, &writer), "remaps_save");
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        public void LoadRemaps(byte[] blob)
        {
            fixed (byte* p = blob)
                AgesCore.Check(Api.remaps_load(Ctx, _handle, p, (ulong)blob.Length), "remaps_load");
            _keysDirty = true;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                stream.Write(new ReadOnlySpan<byte>(data, checked((int)size)));
                return 0;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }
    }
}
