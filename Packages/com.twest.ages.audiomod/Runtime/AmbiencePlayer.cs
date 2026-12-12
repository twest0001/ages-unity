// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.AudioMod
{
    [Serializable]
    public sealed class AmbiencePointSet
    {
        [Tooltip("Tag that layers use to find these points.")]
        public string tag;
        [Tooltip("Transforms in the scene that layers may spawn sounds near.")]
        public Transform[] points = Array.Empty<Transform>();
    }

    /// <summary>
    /// Plays the ambience of a world on a pool of AudioSources: the library says
    /// what to spawn and fade, this traces, plays and reports back. Audio zones
    /// affect each voice as they do any Zone Affected Source.
    /// </summary>
    [AddComponentMenu("AGES/Audio Modulation/Ambience Player")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodComponent.png")]
    public sealed unsafe class AmbiencePlayer : MonoBehaviour
    {
        [Tooltip("Empty = the first active world")] public AudioModWorld world;
        [Tooltip("Palettes that start playing when the component is enabled.")]
        public List<AmbiencePalette> startPalettes = new List<AmbiencePalette>();
        [Tooltip("Groups of points that layers can spawn near, each with its own tag.")]
        public List<AmbiencePointSet> pointSets = new List<AmbiencePointSet>();
        [Tooltip("Physics layers that the placement ray of layers can hit.")]
        public LayerMask traceMask = ~0;
        [Range(0f, 1f)] public float spatialBlend = 1f;

        sealed class Voice
        {
            public ulong id;
            public AudioSource source;
            public ZoneAffectedSource zone;
            public float volume, gain, rate; // gain moves by rate per second
        }

        const int CommandsPerFrame = 32;
        readonly AgesAmCommand[] _commands = new AgesAmCommand[CommandsPerFrame];
        readonly List<Voice> _voices = new List<Voice>();
        readonly Stack<Voice> _free = new Stack<Voice>();
        AudioModWorld _world;
        int _epoch;

        void OnEnable() => AudioModBanks.Swapped += SendPoints; // points are a host asset

        void OnDisable()
        {
            AudioModBanks.Swapped -= SendPoints;
            if (_world != null && _world.IsValid && _world.Epoch == _epoch) StopAll();
            foreach (var v in _voices) Recycle(v);
            _voices.Clear();
            _world = null;
        }

        public void StartPalette(AmbiencePalette palette)
        {
            if (_world == null || !_world.IsValid || palette == null) return;
            var system = AudioModSystem.Handle;
            system.Api.palette_start(system.Context, _world.Handle, ModulationBank.IdOf(palette));
        }

        public void StopPalette(AmbiencePalette palette)
        {
            if (_world == null || !_world.IsValid || palette == null) return;
            var system = AudioModSystem.Handle;
            system.Api.palette_stop(system.Context, _world.Handle, ModulationBank.IdOf(palette));
        }

        void StopAll()
        {
            var system = AudioModSystem.Handle;
            system.Api.palette_stop(system.Context, _world.Handle, AgesAudiomodH.AGES_AM_ALL);
            foreach (var v in _voices) system.Api.voice_ended(system.Context, _world.Handle, v.id);
        }

        void SendPoints()
        {
            if (_world == null || !_world.IsValid) return;
            var system = AudioModSystem.Handle;
            foreach (var set in pointSets)
            {
                var positions = new AgesVec3[set.points.Length];
                int count = 0;
                foreach (var t in set.points)
                    if (t != null) positions[count++] = AudioModWorld.ToAges(t.position);
                fixed (AgesVec3* p = positions)
                    system.Api.points_set(system.Context, _world.Handle, AgesCore.NameId(set.tag ?? ""), p, (uint)count);
            }
        }

        void Update()
        {
            var w = world != null ? world : AudioModWorld.Active;
            if (w == null || !w.IsValid) return;
            if (w != _world || w.Epoch != _epoch)
            {
                foreach (var v in _voices) Recycle(v);
                _voices.Clear();
                _world = w;
                _epoch = w.Epoch;
                SendPoints();
                foreach (var palette in startPalettes) StartPalette(palette);
            }

            var at = w.Listener;
            if (at == null) return;
            float dt = w.DeltaTime;
            var listener = new AgesAmListener
            {
                position = AudioModWorld.ToAges(at.position),
                forward = AudioModWorld.ToAges(at.forward),
                up = AudioModWorld.ToAges(at.up),
            };
            var system = AudioModSystem.Handle;
            uint count = 0;
            fixed (AgesAmCommand* commands = _commands)
                system.Api.ambience_update(system.Context, w.Handle, dt, &listener, commands, CommandsPerFrame, &count);
            // Commands that did not fit come with the next call.
            for (int i = 0; i < count; i++) Run(system, w, _commands[i]);
            UpdateVoices(system, w, dt);
        }

        void Run(SystemHandle<AgesAmApi> system, AudioModWorld w, in AgesAmCommand c)
        {
            if (c.type == AgesAudiomodH.AGES_AM_CMD_FADE_OUT)
            {
                foreach (var v in _voices)
                    if (v.id == c.voice_id)
                        v.rate = -v.gain / Mathf.Max(c.fade_time, 0.001f);
                return;
            }
            if (!w.Cooked.LayerById.TryGetValue(c.layer_id, out var layer) || layer.clip == null)
            {
                system.Api.voice_ended(system.Context, w.Handle, c.voice_id);
                return;
            }
            Vector3 position = AudioModWorld.ToUnity(c.position);
            if ((c.flags & AgesAudiomodH.AGES_AM_CMD_FLAG_TRACE) != 0)
            {
                var direction = AudioModWorld.ToUnity(c.trace_vector);
                if (!Physics.Raycast(position, direction, out var hit, c.trace_distance, traceMask))
                {
                    system.Api.voice_ended(system.Context, w.Handle, c.voice_id);
                    return;
                }
                position = hit.point;
                var moved = AudioModWorld.ToAges(position);
                system.Api.voice_moved(system.Context, w.Handle, c.voice_id, &moved);
            }

            var voice = _free.Count > 0 ? _free.Pop() : NewVoice();
            voice.id = c.voice_id;
            voice.volume = c.volume;
            voice.gain = c.fade_time > 0f ? 0f : 1f;
            voice.rate = c.fade_time > 0f ? 1f / c.fade_time : 0f;
            var source = voice.source;
            source.gameObject.SetActive(true);
            source.transform.SetPositionAndRotation(position,
                Quaternion.Euler(c.pitch_angle * Mathf.Rad2Deg, c.yaw * Mathf.Rad2Deg, 0f));
            source.clip = layer.clip;
            source.loop = layer.loopClip;
            source.pitch = c.pitch;
            source.spatialBlend = spatialBlend;
            voice.zone.world = w;
            voice.zone.SetVolume(voice.volume * voice.gain);
            voice.zone.Refresh();
            source.time = Mathf.Min(c.start_ratio * layer.clip.length, Mathf.Max(0f, layer.clip.length - 0.01f));
            source.Play();
            _voices.Add(voice);
        }

        void UpdateVoices(SystemHandle<AgesAmApi> system, AudioModWorld w, float dt)
        {
            for (int i = _voices.Count - 1; i >= 0; i--)
            {
                var v = _voices[i];
                v.gain = Mathf.Clamp01(v.gain + v.rate * dt);
                v.zone.SetVolume(v.volume * v.gain);
                bool faded = v.rate < 0f && v.gain <= 0f;
                // A paused listener stops isPlaying too.
                bool finished = !v.source.isPlaying && !AudioListener.pause
                    && (Application.isFocused || Application.runInBackground);
                if (!faded && !finished) continue;
                system.Api.voice_ended(system.Context, w.Handle, v.id);
                Recycle(v);
                _voices.RemoveAt(i);
            }
        }

        Voice NewVoice()
        {
            var go = new GameObject("Ambience Voice") { hideFlags = HideFlags.DontSave };
            go.transform.SetParent(transform, false);
            var source = go.AddComponent<AudioSource>();
            source.playOnAwake = false;
            var lowPass = go.AddComponent<AudioLowPassFilter>();
            var zone = go.AddComponent<ZoneAffectedSource>();
            zone.lowPass = lowPass;
            return new Voice { source = source, zone = zone };
        }

        void Recycle(Voice v)
        {
            if (v.source == null) return;
            v.source.Stop();
            v.source.gameObject.SetActive(false);
            _free.Push(v);
        }
    }
}
