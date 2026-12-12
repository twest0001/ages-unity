// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Threading;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Music
{
    /// <summary>
    /// One player of the library, rendered on the audio thread into this object's
    /// AudioSource. The callback allocates nothing; events reach the main thread
    /// through a ring and are raised in Update.
    /// </summary>
    [Icon("Packages/com.twest.ages.music/Editor/Icons/AgesMusicPlayer.png")]
    [HelpURL("Packages/com.twest.ages.music/Documentation~/index.md")]
    [RequireComponent(typeof(AudioSource))]
    [DefaultExecutionOrder(-200)]
    [AddComponentMenu("AGES/Music/Music Player")]
    public sealed unsafe class AgesMusicPlayer : MonoBehaviour
    {
        const int MaxFrames = 4096, EventsPerCall = 256, RingSize = 1024;

        [Tooltip("Song this player plays.")]
        [SerializeField] AgesSong song;
        [Tooltip("Instrument for each song track, in track order.")]
        [SerializeField] AgesInstrument[] trackInstruments = Array.Empty<AgesInstrument>();
        [Tooltip("Start playing as soon as the component is enabled.")]
        public bool playOnEnable = true;

        [Tooltip("bar, beat in bar")]
        public UnityEvent<int, int> OnBeat = new UnityEvent<int, int>(); // bar, beat in bar
        [Tooltip("Called at the start of each bar with the bar number.")]
        public UnityEvent<int> OnBar = new UnityEvent<int>();
        [Tooltip("Called when a new section of the song begins, with the section number.")]
        public UnityEvent<int> OnSection = new UnityEvent<int>();
        /// <summary>Every event, on the main thread.</summary>
        public event Action<AgesMusEvent> Received;

        AgesMusicWorld _world;
        AgesMusPlayer _handle;
        NativeArray<float> _audio;
        NativeArray<AgesMusEvent> _events, _ring;
        NativeArray<AgesMusRenderItem> _item;
        float* _audioPtr;
        AgesMusEvent* _eventsPtr, _ringPtr;
        AgesMusRenderItem* _itemPtr;
        void* _context;
        void* _api;
        AudioClip _silence;
        int _fenced, _inCallback, _head, _tail, _lost;

        public AgesSong Song => song;
        public bool IsCreated => _handle.id != 0;
        /// <summary>Events dropped because the main thread fell behind.</summary>
        public int LostEvents => Volatile.Read(ref _lost);

        void OnEnable()
        {
            _world = AgesMusicWorld.Instance;
            _audio = new NativeArray<float>(MaxFrames * 2, Allocator.Persistent);
            _events = new NativeArray<AgesMusEvent>(EventsPerCall, Allocator.Persistent);
            _ring = new NativeArray<AgesMusEvent>(RingSize, Allocator.Persistent);
            _item = new NativeArray<AgesMusRenderItem>(1, Allocator.Persistent);
            _audioPtr = (float*)_audio.GetUnsafePtr();
            _eventsPtr = (AgesMusEvent*)_events.GetUnsafePtr();
            _ringPtr = (AgesMusEvent*)_ring.GetUnsafePtr();
            _itemPtr = (AgesMusRenderItem*)_item.GetUnsafePtr();
            _head = _tail = 0;
            _world.Add(this);
            Create();
            AudioSettings.OnAudioConfigurationChanged += OnAudioConfigurationChanged;
            var source = GetComponent<AudioSource>();
            if (source.clip == null)
            {
                // Unity only runs the audio filter of a playing source, and a source with no clip does not play.
                _silence = AudioClip.Create("AGES music silence", 1024, 1, AudioSettings.outputSampleRate, false);
                source.clip = _silence;
                source.loop = true;
            }
            if (!source.isPlaying) source.Play();
        }

        void OnDisable()
        {
            AudioSettings.OnAudioConfigurationChanged -= OnAudioConfigurationChanged;
            if (_world != null) _world.Remove(this);
            Release();
            if (_silence != null)
            {
                var source = GetComponent<AudioSource>();
                if (source.clip == _silence) { source.Stop(); source.clip = null; }
                Destroy(_silence);
                _silence = null;
            }
        }

        void Create()
        {
            ulong songId = song != null ? _world.Register(song) : 0;
            var desc = new AgesMusPlayerDesc
            {
                size = (uint)sizeof(AgesMusPlayerDesc),
                version = AgesMusicH.AGES_MUS_PLAYER_DESC_VERSION,
                song_id = songId,
                sample_rate = (uint)AudioSettings.outputSampleRate,
                flags = playOnEnable ? (uint)AgesMusicH.AGES_MUS_PLAYER_AUTOPLAY : 0u,
            };
            AgesMusPlayer handle;
            AgesCore.Check(_world.Api.player_create(_world.Context, &desc, &handle), "player_create");
            for (int track = 0; track < trackInstruments.Length; track++)
                if (trackInstruments[track] != null)
                    Post(handle, AgesMusicH.AGES_MUS_CMD_BIND_TRACK, MusicQuantize.Now, (uint)track,
                        _world.Register(trackInstruments[track]));
            _context = _world.Context;
            _api = MusicSystem.Handle.Desc->api;
            _handle = handle;
        }

        // Stop the callback, destroy the native player and free the buffers.
        internal void Release()
        {
            if (!_audio.IsCreated) return;
            Fence();
            if (_handle.id != 0 && MusicSystem.Handle.IsAttached) _world.Api.player_destroy(_world.Context, _handle);
            _handle = default;
            _audio.Dispose();
            _events.Dispose();
            _ring.Dispose();
            _item.Dispose();
            Volatile.Write(ref _fenced, 0);
        }

        // False if a callback did not leave in time (the player is then unfenced).
        internal bool Fence()
        {
            Interlocked.Exchange(ref _fenced, 1);
            var wait = new SpinWait();
            var watch = System.Diagnostics.Stopwatch.StartNew();
            while (Volatile.Read(ref _inCallback) != 0)
            {
                if (watch.ElapsedMilliseconds > 500)
                {
                    Volatile.Write(ref _fenced, 0);
                    return false;
                }
                wait.SpinOnce();
            }
            return true;
        }

        internal void Unfence(void* context, void* api)
        {
            _context = context;
            _api = api;
            Interlocked.Exchange(ref _fenced, 0);
        }

        void OnAudioConfigurationChanged(bool deviceWasChanged)
        {
            if (!Fence()) return;
            if (_handle.id != 0) _world.Api.player_destroy(_world.Context, _handle);
            _handle = default;
            Create();
            Interlocked.Exchange(ref _fenced, 0);
        }

        // ---- commands -----------------------------------------------------------

        public void Play() => Post(AgesMusicH.AGES_MUS_CMD_PLAY);
        public void Stop() => Post(AgesMusicH.AGES_MUS_CMD_STOP);
        public void Pause() => Post(AgesMusicH.AGES_MUS_CMD_PAUSE);
        public void Continue() => Post(AgesMusicH.AGES_MUS_CMD_CONTINUE);

        public void Seek(int bar, float beat = 1, MusicQuantize quantize = MusicQuantize.Now) =>
            Post(AgesMusicH.AGES_MUS_CMD_SEEK, quantize, (uint)AgesMusicH.AGES_MUS_UNIT_BAR_BEAT, (ulong)(long)bar, beat);

        public void JumpToSection(int section, MusicQuantize quantize = MusicQuantize.Bar) =>
            Post(AgesMusicH.AGES_MUS_CMD_JUMP_SECTION, quantize, (uint)section);

        public void LoopSection(int section, MusicQuantize quantize = MusicQuantize.Now) =>
            Post(AgesMusicH.AGES_MUS_CMD_LOOP_SECTION, quantize, section < 0 ? uint.MaxValue : (uint)section);

        public void SetPattern(int slot, AgesPattern pattern, AgesInstrument instrument,
            MusicQuantize quantize = MusicQuantize.Bar)
        {
            if (instrument != null)
                Post(AgesMusicH.AGES_MUS_CMD_BIND_SEQUENCE, MusicQuantize.Now, (uint)slot, _world.Register(instrument));
            Post(AgesMusicH.AGES_MUS_CMD_SET_PATTERN, quantize, (uint)slot,
                pattern != null ? _world.Register(pattern) : 0);
        }

        /// <summary>Queue one command. False if the queue is full or an argument was refused.</summary>
        public bool Post(int kind, MusicQuantize quantize = MusicQuantize.Now, uint index = 0, ulong bits = 0,
            float value = 0, float seconds = 0) => _handle.id != 0 && Post(_handle, kind, quantize, index, bits, value, seconds);

        bool Post(AgesMusPlayer player, int kind, MusicQuantize quantize, uint index, ulong bits, float value = 0,
            float seconds = 0)
        {
            var command = new AgesMusCommand
            {
                player = player, kind = kind, quantize = (int)quantize, index = index, bits = bits,
                value = value, seconds = seconds,
            };
            return _world.Api.player_post(_world.Context, &command, 1) >= 0;
        }

        /// <summary>The player's position after the last rendered block.</summary>
        public bool TryGetState(out AgesMusPlayerState state)
        {
            state = new AgesMusPlayerState
            {
                size = (uint)sizeof(AgesMusPlayerState),
                version = AgesMusicH.AGES_MUS_PLAYER_STATE_VERSION,
            };
            if (_handle.id == 0) return false;
            var handle = _handle;
            fixed (AgesMusPlayerState* p = &state)
                return _world.Api.player_state(_world.Context, &handle, 1, p) >= 0;
        }

        // ---- audio and events ---------------------------------------------------

        void OnAudioFilterRead(float[] data, int channels)
        {
            Interlocked.Exchange(ref _inCallback, 1);
            if (Volatile.Read(ref _fenced) == 0 && _handle.id != 0) Render(data, channels);
            Interlocked.Exchange(ref _inCallback, 0);
        }

        void Render(float[] data, int channels)
        {
            var api = (AgesMusApi*)_api;
            int total = data.Length / channels, done = 0;
            while (done < total)
            {
                int frames = Math.Min(total - done, MaxFrames);
                *_itemPtr = new AgesMusRenderItem
                {
                    player = _handle,
                    @out = _audioPtr,
                    out_channels = channels == 1 ? 1u : 2u,
                };
                var packet = new AgesMusRenderPacket
                {
                    size = (uint)sizeof(AgesMusRenderPacket),
                    version = AgesMusicH.AGES_MUS_RENDER_PACKET_VERSION,
                    items = _itemPtr,
                    events = _eventsPtr,
                    item_count = 1,
                    frames = (uint)frames,
                    events_per_item = EventsPerCall,
                };
                if (api->render_range(_context, &packet, 0, 1) < 0 || _itemPtr->status < 0) return;
                if (channels == 1)
                    for (int f = 0; f < frames; f++) data[done + f] += _audioPtr[f];
                else
                    for (int f = 0; f < frames; f++)
                    {
                        data[(done + f) * channels] += _audioPtr[2 * f];
                        data[(done + f) * channels + 1] += _audioPtr[2 * f + 1];
                    }
                int count = (int)Math.Min(_itemPtr->event_count, (uint)EventsPerCall);
                if (_itemPtr->event_count > EventsPerCall) Interlocked.Increment(ref _lost);
                int tail = _tail;
                for (int i = 0; i < count; i++)
                {
                    if (tail - Volatile.Read(ref _head) >= RingSize)
                    {
                        Interlocked.Increment(ref _lost);
                        break;
                    }
                    _ringPtr[tail & (RingSize - 1)] = _eventsPtr[i];
                    tail++;
                }
                Volatile.Write(ref _tail, tail);
                done += frames;
            }
        }

        void Update()
        {
            if (!_ring.IsCreated) return;
            int tail = Volatile.Read(ref _tail);
            while (_head != tail)
            {
                AgesMusEvent e = _ringPtr[_head & (RingSize - 1)];
                Volatile.Write(ref _head, _head + 1);
                if (e.kind == AgesMusicH.AGES_MUS_EVENT_BEAT) OnBeat.Invoke((int)e.bits, (int)e.index);
                else if (e.kind == AgesMusicH.AGES_MUS_EVENT_BAR) OnBar.Invoke((int)e.bits);
                else if (e.kind == AgesMusicH.AGES_MUS_EVENT_SECTION) OnSection.Invoke((int)e.index);
                Received?.Invoke(e);
                if (!_ring.IsCreated) return; // a handler disabled the player
            }
        }
    }
}
