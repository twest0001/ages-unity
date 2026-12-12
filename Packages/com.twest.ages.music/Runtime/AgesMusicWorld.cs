// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Music
{
    /// <summary>
    /// Owns what the music library holds for the scene: registered songs, samples,
    /// instruments and patterns, and the players. Re-registers them across a hot
    /// swap and fences the audio callbacks while it happens. Made on first use.
    /// </summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesMusicWorld.png")]
    [DefaultExecutionOrder(-300)]
    [AddComponentMenu("AGES/Music/Music World")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesMusicWorld : MonoBehaviour, IHotSwapParticipant, IHotSwapFence
    {
        sealed class Pcm
        {
            public ulong id;
            public NativeArray<float> frames;
            public uint channels, rate;
        }

        static AgesMusicWorld s_Instance;

        readonly Dictionary<ulong, AgesSong> _songs = new Dictionary<ulong, AgesSong>();
        readonly Dictionary<AudioClip, Pcm> _samples = new Dictionary<AudioClip, Pcm>();
        readonly Dictionary<ulong, AgesInstrument> _instruments = new Dictionary<ulong, AgesInstrument>();
        readonly Dictionary<ulong, AgesPattern> _patterns = new Dictionary<ulong, AgesPattern>();
        readonly List<AgesMusicPlayer> _players = new List<AgesMusicPlayer>();
        ulong _nextSample = 1;
        bool _attached;

        /// <summary>The scene's world, made now if there is none.</summary>
        public static AgesMusicWorld Instance
        {
            get
            {
                if (s_Instance != null) return s_Instance;
                var found = FindAnyObjectByType<AgesMusicWorld>();
                if (found == null) found = new GameObject("AGES Music World").AddComponent<AgesMusicWorld>();
                found.Attach();
                return found;
            }
        }

        public static AgesMusicWorld Existing => s_Instance;
        public int SongCount => _songs.Count;
        public int SampleCount => _samples.Count;
        public int InstrumentCount => _instruments.Count;
        public int PatternCount => _patterns.Count;
        public int PlayerCount => _players.Count;
        public bool IsAttached => _attached;
        public event Action<AgesSwapReport> Swapped;

        string IHotSwapParticipant.SystemName => MusicSystem.Name;

        internal ref AgesMusApi Api => ref MusicSystem.Handle.Api;
        internal void* Context => MusicSystem.Handle.Context;

        void OnEnable() => Attach();
        void OnDisable() => Shutdown();

        public void Attach()
        {
            if (_attached || (s_Instance != null && s_Instance != this)) return;
            MusicSystem.Open();
            s_Instance = this;
            _attached = true;
            HotSwap.Add(this);
        }

        /// <summary>Destroy the players, then drop every asset. Call before closing the library.</summary>
        public void Shutdown()
        {
            if (!_attached) return;
            _attached = false;
            HotSwap.Remove(this);
            for (int i = _players.Count - 1; i >= 0; i--) _players[i].Release();
            _players.Clear();
            if (MusicSystem.Handle.IsAttached)
            {
                foreach (var id in _patterns.Keys) Api.pattern_unregister(Context, id);
                foreach (var id in _instruments.Keys) Api.instrument_unregister(Context, id);
                foreach (var pcm in _samples.Values) Api.sample_unregister(Context, pcm.id);
                foreach (var id in _songs.Keys) Api.song_unregister(Context, id);
            }
            foreach (var pcm in _samples.Values) pcm.frames.Dispose();
            _samples.Clear();
            _instruments.Clear();
            _patterns.Clear();
            _songs.Clear();
            if (s_Instance == this) s_Instance = null;
        }

        internal void Add(AgesMusicPlayer player) => _players.Add(player);
        internal void Remove(AgesMusicPlayer player) => _players.Remove(player);

        // ---- assets -----------------------------------------------------------

        /// <summary>Make a song known to the library; returns its id.</summary>
        public ulong Register(AgesSong song)
        {
            Attach();
            if (_songs.ContainsKey(song.Id)) return song.Id;
            AgesCore.Check(RegisterSong(Context, ref Api, song), $"song_register({song.name})");
            _songs.Add(song.Id, song);
            return song.Id;
        }

        static int RegisterSong(void* ctx, ref AgesMusApi api, AgesSong song)
        {
            var desc = new AgesMusSongDesc
            {
                size = (uint)sizeof(AgesMusSongDesc),
                version = AgesMusicH.AGES_MUS_SONG_DESC_VERSION,
                default_bpm = song.defaultBpm,
                count_in_bars = song.countInBars,
                length_bars = song.lengthBars,
                flags = song.loop ? (uint)AgesMusicH.AGES_MUS_SONG_LOOP : 0u,
            };
            fixed (byte* midi = song.Midi)
            {
                if (song.Midi.Length > 0)
                {
                    desc.midi = midi;
                    desc.midi_bytes = (ulong)song.Midi.Length;
                }
                return api.song_register(ctx, song.Id, &desc);
            }
        }

        Pcm Register(AudioClip clip)
        {
            if (_samples.TryGetValue(clip, out var known)) return known;
            var managed = new float[clip.samples * clip.channels];
            if (clip.channels > 2 || managed.Length == 0 || !clip.GetData(managed, 0))
                throw new InvalidOperationException($"{clip.name}: needs 1 or 2 channels of readable sample data " +
                                                    "(load type Decompress On Load)");
            var pcm = new Pcm
            {
                id = _nextSample++,
                frames = new NativeArray<float>(managed, Allocator.Persistent),
                channels = (uint)clip.channels,
                rate = (uint)clip.frequency,
            };
            int result = RegisterSample(Context, ref Api, pcm);
            if (result < 0) pcm.frames.Dispose();
            AgesCore.Check(result, $"sample_register({clip.name})");
            _samples.Add(clip, pcm);
            return pcm;
        }

        static int RegisterSample(void* ctx, ref AgesMusApi api, Pcm pcm)
        {
            var desc = new AgesMusSampleDesc
            {
                size = (uint)sizeof(AgesMusSampleDesc),
                version = AgesMusicH.AGES_MUS_SAMPLE_DESC_VERSION,
                frames = pcm.frames.GetUnsafeReadOnlyPtr(),
                frame_count = (ulong)(pcm.frames.Length / (int)pcm.channels),
                channels = pcm.channels,
                sample_rate = pcm.rate,
                format = (int)AgesMusicH.AGES_MUS_PCM_F32,
                flags = (uint)AgesMusicH.AGES_MUS_REGISTER_RETAIN,
            };
            return api.sample_register(ctx, pcm.id, &desc);
        }

        /// <summary>Make an instrument and its clips known to the library; returns its id.</summary>
        public ulong Register(AgesInstrument instrument)
        {
            Attach();
            if (_instruments.ContainsKey(instrument.Id)) return instrument.Id;
            foreach (var zone in instrument.zones)
                if (zone.clip != null) Register(zone.clip);
            AgesCore.Check(RegisterInstrument(Context, ref Api, instrument), $"instrument_register({instrument.name})");
            _instruments.Add(instrument.Id, instrument);
            return instrument.Id;
        }

        int RegisterInstrument(void* ctx, ref AgesMusApi api, AgesInstrument instrument)
        {
            var zones = new List<AgesMusZone>();
            foreach (var zone in instrument.zones)
            {
                if (zone.clip == null || !_samples.TryGetValue(zone.clip, out var pcm)) continue;
                zones.Add(new AgesMusZone
                {
                    sample_id = pcm.id,
                    root_note = zone.rootNote,
                    min_note = zone.minNote,
                    max_note = zone.maxNote,
                    min_velocity = zone.minVelocity,
                    max_velocity = zone.maxVelocity,
                    gain_db = zone.gainDb,
                    pan = zone.pan,
                    flags = (uint)AgesMusicH.AGES_MUS_ZONE_VELOCITY_GAIN |
                            (zone.loop ? (uint)AgesMusicH.AGES_MUS_ZONE_LOOP : 0u),
                    loop_end = zone.loop ? (uint)zone.clip.samples : 0u,
                    priority = 50,
                });
            }
            var array = zones.ToArray();
            var desc = new AgesMusInstrumentDesc
            {
                size = (uint)sizeof(AgesMusInstrumentDesc),
                version = AgesMusicH.AGES_MUS_INSTRUMENT_DESC_VERSION,
                zone_count = (uint)array.Length,
                volume_db = instrument.volumeDb,
                bend_down_cents = -200,
                bend_up_cents = 200,
            };
            desc.adsr_0 = new AgesMusAdsr
            {
                target = (int)AgesMusicH.AGES_MUS_MOD_VOLUME,
                flags = (uint)AgesMusicH.AGES_MUS_MOD_ENABLED,
                attack = instrument.attack,
                decay = instrument.decay,
                sustain = instrument.sustain,
                release = instrument.release,
            };
            fixed (AgesMusZone* p = array)
            {
                desc.zones = p;
                return api.instrument_register(ctx, instrument.Id, &desc);
            }
        }

        /// <summary>Make a pattern known to the library; returns its id.</summary>
        public ulong Register(AgesPattern pattern)
        {
            Attach();
            if (_patterns.ContainsKey(pattern.Id)) return pattern.Id;
            AgesCore.Check(RegisterPattern(Context, ref Api, pattern), $"pattern_register({pattern.name})");
            _patterns.Add(pattern.Id, pattern);
            return pattern.Id;
        }

        static int RegisterPattern(void* ctx, ref AgesMusApi api, AgesPattern pattern)
        {
            int rowsPerPage = pattern.rows.Length / Math.Max(1, pattern.pages);
            var rows = new AgesMusPatternRow[rowsPerPage * pattern.pages];
            for (int i = 0; i < rows.Length; i++)
            {
                var row = pattern.rows[i];
                rows[i] = new AgesMusPatternRow
                {
                    note = row.note,
                    velocity = row.velocity,
                    on_mask = row.on,
                    tie_mask = row.tie,
                    flags = row.muted ? (uint)AgesMusicH.AGES_MUS_ROW_MUTED : 0u,
                };
            }
            fixed (AgesMusPatternRow* p = rows)
            {
                var desc = new AgesMusPatternDesc
                {
                    size = (uint)sizeof(AgesMusPatternDesc),
                    version = AgesMusicH.AGES_MUS_PATTERN_DESC_VERSION,
                    rows = p,
                    row_count = (uint)rowsPerPage,
                    page_count = (uint)pattern.pages,
                    steps_per_page = (uint)pattern.stepsPerPage,
                    step_unit = (int)pattern.step,
                    flags = (pattern.loop ? (uint)AgesMusicH.AGES_MUS_PATTERN_LOOP : 0u) |
                            (pattern.autoPage ? (uint)AgesMusicH.AGES_MUS_PATTERN_AUTO_PAGE : 0u),
                };
                return api.pattern_register(ctx, pattern.Id, &desc);
            }
        }

        // ---- hot swap -----------------------------------------------------------

        // The state blob stores assets by id: register them all under the same ids.
        bool IHotSwapParticipant.ReRegisterAssets(void* ctx, void* api)
        {
            AgesMusApi table = *(AgesMusApi*)api;
            foreach (var song in _songs.Values)
                if (RegisterSong(ctx, ref table, song) < 0) return false;
            foreach (var pcm in _samples.Values)
                if (RegisterSample(ctx, ref table, pcm) < 0) return false;
            foreach (var instrument in _instruments.Values)
                if (RegisterInstrument(ctx, ref table, instrument) < 0) return false;
            foreach (var pattern in _patterns.Values)
                if (RegisterPattern(ctx, ref table, pattern) < 0) return false;
            return true;
        }

        void IHotSwapParticipant.OnSwapped(in AgesSwapReport report) => Swapped?.Invoke(report);

        bool IHotSwapFence.Fence(string system)
        {
            foreach (var player in _players)
                if (!player.Fence())
                {
                    foreach (var other in _players) other.Unfence(Context, MusicSystem.Handle.Desc->api);
                    return false;
                }
            return true;
        }

        void IHotSwapFence.Unfence(string system, void* ctx, void* api, bool swapped)
        {
            foreach (var player in _players) player.Unfence(ctx, api);
        }
    }
}
