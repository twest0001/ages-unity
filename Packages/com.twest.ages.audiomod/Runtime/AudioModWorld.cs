// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>
    /// One library world: updates the buses of a bank every frame, follows the
    /// listener through the audio zones and applies them to registered sources.
    /// Nothing here allocates in Update once the source count is stable.
    /// </summary>
    [DefaultExecutionOrder(-50)]
    [AddComponentMenu("AGES/Audio Modulation/Audio Modulation World")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodWorld.png")]
    public sealed unsafe class AudioModWorld : MonoBehaviour
    {
        [Tooltip("Bank of buses, generators, patches, mixes, and palettes this world runs.")]
        public ModulationBank bank;
        [Tooltip("Random seed; the same seed gives the same random results.")]
        public uint seed = 1;
        [Tooltip("Run on real time, ignoring Time.timeScale, instead of scaled game time.")]
        public bool unscaledTime;
        [Tooltip("Where the zones and the ambience listen from; empty = the AudioListener")]
        public Transform listener;
        [Tooltip("Bus mixes that become active as soon as the world starts.")]
        public List<BusMix> startMixes = new List<BusMix>();

        /// <summary>The first enabled world.</summary>
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] public static AudioModWorld Active { get; private set; }
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] static readonly List<AudioModWorld> s_Worlds = new List<AudioModWorld>();

        AgesAmWorld _world;
        CookedBank _cooked;
        AgesAmListenerState _listenerState;
        readonly List<ZoneAffectedSource> _sources = new List<ZoneAffectedSource>();
        AgesVec3[] _positions = Array.Empty<AgesVec3>();
        AgesAmSourceState[] _states = Array.Empty<AgesAmSourceState>();

        public AgesAmWorld Handle => _world;
        public CookedBank Cooked => _cooked;
        public bool IsValid => _world.id != 0 && AudioModSystem.Handle.IsAttached;
        public AgesAmListenerState ListenerState => _listenerState;
        /// <summary>Increases each time the native world is created: zones send themselves again.</summary>
        public int Epoch { get; private set; }
        public float DeltaTime => unscaledTime ? Time.unscaledDeltaTime : Time.deltaTime;

        void OnEnable()
        {
            if (bank == null) { Debug.LogWarning("Audio Mod World has no bank.", this); return; }
            var system = AudioModSystem.Open();
            _cooked = AudioModBanks.Acquire(bank);
            var desc = new AgesAmWorldDesc
            {
                size = (uint)sizeof(AgesAmWorldDesc), version = 1, bank_id = ModulationBank.IdOf(bank), seed = seed,
            };
            AgesAmWorld world;
            AgesCore.Check(system.Api.world_create(system.Context, &desc, &world), "world_create");
            _world = world;
            Epoch++;
            system.Closed += OnClosed;
            s_Worlds.Add(this);
            if (Active == null) Active = this;
            foreach (var mix in startMixes) ActivateMix(mix);
        }

        void OnDisable()
        {
            if (_cooked == null) return;
            var system = AudioModSystem.Handle;
            system.Closed -= OnClosed;
            if (IsValid) system.Api.world_destroy(system.Context, _world);
            _world = default;
            _cooked = null;
            AudioModBanks.Release(bank);
            s_Worlds.Remove(this);
            if (Active == this) Active = s_Worlds.Count > 0 ? s_Worlds[0] : null;
        }

        void OnClosed() => _world = default;

        void Update()
        {
            if (!IsValid) return;
            var system = AudioModSystem.Handle;
            float dt = DeltaTime;
            system.Api.world_update(system.Context, _world, dt);

            var at = Listener;
            if (at == null) return;
            AgesVec3 position = ToAges(at.position);
            AgesAmListenerState state;
            if (system.Api.listener_update(system.Context, _world, &position, dt, &state) >= 0) _listenerState = state;
            ApplySources(system);
        }

        public Transform Listener
        {
            get
            {
                if (listener != null) return listener;
                var found = FindAnyObjectByType<AudioListener>();
                if (found != null) listener = found.transform;
                return listener;
            }
        }

        public static AgesVec3 ToAges(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        internal void AddSource(ZoneAffectedSource source) { if (!_sources.Contains(source)) _sources.Add(source); }
        internal void RemoveSource(ZoneAffectedSource source) => _sources.Remove(source);

        internal void Evaluate(ZoneAffectedSource source)
        {
            if (!IsValid) return;
            var system = AudioModSystem.Handle;
            var position = ToAges(source.transform.position);
            var state = source.State;
            if (system.Api.zones_sources(system.Context, _world, &position, &state, 0, 1) >= 0) source.Apply(state);
        }

        void ApplySources(SystemHandle<AgesAmApi> system)
        {
            int count = _sources.Count;
            if (count == 0) return;
            if (_positions.Length < count)
            {
                int size = Mathf.NextPowerOfTwo(count);
                _positions = new AgesVec3[size];
                _states = new AgesAmSourceState[size];
            }
            for (int i = 0; i < count; i++)
            {
                _positions[i] = ToAges(_sources[i].transform.position);
                _states[i] = _sources[i].State;
            }
            fixed (AgesVec3* p = _positions)
            fixed (AgesAmSourceState* s = _states)
                if (system.Api.zones_sources(system.Context, _world, p, s, 0, (uint)count) < 0) return;
            for (int i = 0; i < count; i++) _sources[i].Apply(_states[i]);
        }

        public void ActivateMix(BusMix mix)
        {
            if (!IsValid || mix == null) return;
            var system = AudioModSystem.Handle;
            system.Api.mix_activate(system.Context, _world, ModulationBank.IdOf(mix));
        }

        public void DeactivateMix(BusMix mix)
        {
            if (!IsValid || mix == null) return;
            var system = AudioModSystem.Handle;
            system.Api.mix_deactivate(system.Context, _world, ModulationBank.IdOf(mix));
        }

        /// <summary>Override one bus with a normalised value; fade in seconds, negative = default.</summary>
        public void SetBus(ControlBus bus, float value, float fade = -1f)
        {
            if (!IsValid || bus == null) return;
            var system = AudioModSystem.Handle;
            system.Api.bus_set_value(system.Context, _world, ModulationBank.IdOf(bus), value, fade);
        }

        public void ClearBus(ControlBus bus, float fade = -1f)
        {
            if (!IsValid || bus == null) return;
            var system = AudioModSystem.Handle;
            system.Api.bus_clear_value(system.Context, _world, ModulationBank.IdOf(bus), fade);
        }

        public void Retrigger(ModulationGenerator generator)
        {
            if (!IsValid || generator == null) return;
            var system = AudioModSystem.Handle;
            system.Api.generator_retrigger(system.Context, _world, ModulationBank.IdOf(generator));
        }

        /// <summary>The value of a bus, patch or generator asset as of this frame's update.</summary>
        public bool TryRead(UnityEngine.Object asset, out AgesAmValue value)
        {
            value = default;
            if (!IsValid || asset == null) return false;
            uint kind = asset is ModulationPatch ? AgesAudiomodH.AGES_AM_VALUE_PATCH
                : asset is ModulationGenerator ? AgesAudiomodH.AGES_AM_VALUE_GENERATOR
                : AgesAudiomodH.AGES_AM_VALUE_BUS;
            var reference = new AgesAmValueRef { kind = kind, id = ModulationBank.IdOf(asset) };
            AgesAmValue read;
            var system = AudioModSystem.Handle;
            if (system.Api.values_read(system.Context, _world, &reference, 1, &read) < 0) return false;
            value = read;
            return (read.flags & AgesAudiomodH.AGES_AM_VALUE_FLAG_VALID) != 0;
        }
    }
}
