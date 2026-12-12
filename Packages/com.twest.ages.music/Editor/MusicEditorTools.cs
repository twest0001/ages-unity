// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Music.EditorTools
{
    internal static class MusicNames
    {
        static readonly string[] Names = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        public static string Note(int note) => Names[((note % 12) + 12) % 12] + (note / 12 - 1);
        public static bool IsBlack(int note) { int n = ((note % 12) + 12) % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }
    }

    internal static class MusicStyles
    {
        public const string Package = "com.twest.ages.music";
        public const string Docs = "Packages/com.twest.ages.music/Documentation~/index.md";
        const string SheetPath = "Packages/com.twest.ages.music/Editor/UI/AgesMusic.uss";

        public static T With<T>(this T element) where T : VisualElement
        {
            var sheet = AssetDatabase.LoadAssetAtPath<StyleSheet>(SheetPath);
            if (sheet != null && !element.styleSheets.Contains(sheet)) element.styleSheets.Add(sheet);
            return element;
        }

        public static Texture2D Icon(string name) =>
            AssetDatabase.LoadAssetAtPath<Texture2D>($"Packages/{Package}/Editor/Icons/{name}.png");
    }

    /// <summary>What the library reads out of a song: used by the song inspector and the player inspector.</summary>
    internal sealed class SongReport
    {
        public sealed class Track { public int Index; public string Name; public int Notes, MinNote, MaxNote; }
        public sealed class Section { public string Name; public int Tick, Length; }

        public bool Ok;
        public string Error;
        public float Bars, Bpm;
        public double Seconds;
        public int Numerator = 4, Denominator = 4, Tempos, Signatures;
        public readonly List<Track> Tracks = new List<Track>();
        public readonly List<Section> Sections = new List<Section>();
    }

    internal static unsafe class MusicInfo
    {
        const ulong TempId = 0x5EED000000000000UL;

        public static SongReport Read(AgesSong song)
        {
            var report = new SongReport();
            if (song == null) { report.Error = "No song."; return report; }
            ulong id = song.Id ^ TempId;
            bool registered = false;
            SystemHandle<AgesMusApi> handle = null;
            try
            {
                handle = MusicSystem.Open();
                ref AgesMusApi api = ref handle.Api;
                void* context = handle.Context;
                var desc = new AgesMusSongDesc
                {
                    size = (uint)sizeof(AgesMusSongDesc),
                    version = AgesMusicH.AGES_MUS_SONG_DESC_VERSION,
                    default_bpm = song.defaultBpm,
                    count_in_bars = song.countInBars,
                    length_bars = song.lengthBars,
                    flags = song.loop ? (uint)AgesMusicH.AGES_MUS_SONG_LOOP : 0u,
                };
                int result;
                fixed (byte* midi = song.Midi)
                {
                    if (song.Midi.Length > 0) { desc.midi = midi; desc.midi_bytes = (ulong)song.Midi.Length; }
                    result = api.song_register(context, id, &desc);
                }
                if (result < 0) { report.Error = "The library rejected this file. Is it a standard MIDI file (format 0 or 1)?"; return report; }
                registered = true;

                var info = new AgesMusSongInfo { size = (uint)sizeof(AgesMusSongInfo), version = AgesMusicH.AGES_MUS_SONG_INFO_VERSION };
                if (api.song_info(context, id, &info) < 0) { report.Error = "The library could not describe this song."; return report; }
                report.Bars = info.length_bars;
                report.Seconds = info.length_ms / 1000.0;
                report.Bpm = info.initial_bpm;
                report.Numerator = info.numerator;
                report.Denominator = info.denominator;
                report.Tempos = (int)info.tempo_count;
                report.Signatures = (int)info.signature_count;

                uint count = Math.Min(info.track_count, 64u), total;
                var tracks = new AgesMusTrackInfo[Math.Max(1, (int)count)];
                fixed (AgesMusTrackInfo* t = tracks)
                    if (count > 0 && api.song_tracks(context, id, 0, count, t, &total) >= 0)
                        for (int i = 0; i < count; i++)
                            report.Tracks.Add(new SongReport.Track
                            {
                                Index = i, Name = Marshal.PtrToStringAnsi((IntPtr)t[i].name) ?? "",
                                Notes = (int)t[i].note_count, MinNote = t[i].min_note, MaxNote = t[i].max_note,
                            });

                uint sections = Math.Min(info.section_count, 256u);
                var markers = new AgesMusMarker[Math.Max(1, (int)sections)];
                fixed (AgesMusMarker* m = markers)
                    if (sections > 0 && api.song_markers(context, id, AgesMusicH.AGES_MUS_MARKER_SECTION, 0, sections, m, &total) >= 0)
                        for (int i = 0; i < sections; i++)
                            report.Sections.Add(new SongReport.Section
                            {
                                Name = Marshal.PtrToStringAnsi((IntPtr)m[i].name) ?? "", Tick = m[i].tick, Length = m[i].length_ticks,
                            });
                report.Ok = true;
            }
            catch (Exception e) { report.Error = e.Message; }
            finally
            {
                if (registered && handle != null) handle.Api.song_unregister(handle.Context, id);
            }
            return report;
        }
    }

    /// <summary>
    /// Renders an instrument or a pattern offline through the library, for the audition
    /// buttons: no scene object, no audio callback, the same code a player runs.
    /// </summary>
    internal static unsafe class MusicPreview
    {
        public const int Rate = 48000;
        const int Block = 1024;
        const ulong SongId = ulong.MaxValue - 11, InstrumentId = ulong.MaxValue - 12, PatternId = ulong.MaxValue - 13;
        const ulong SampleBase = 0xAE00000000000000UL;

        /// <summary>One note held for four sixteenth steps (0.5 s at 120 bpm), then its release.</summary>
        public static float[] Note(AgesInstrument instrument, int note, int velocity)
        {
            var row = new AgesMusPatternRow { note = note, velocity = velocity, on_mask = 1, tie_mask = 0b1110 };
            return Render(instrument, new[] { row }, 1, 16, (int)MusicQuantize.Sixteenth, 0, 2.0f);
        }

        /// <summary>The first page of a pattern, <paramref name="bars"/> bars at 120 bpm.</summary>
        public static float[] Pattern(AgesPattern pattern, AgesInstrument instrument, float seconds)
        {
            int perPage = pattern.rows.Length / Math.Max(1, pattern.pages);
            var rows = new AgesMusPatternRow[Math.Max(1, perPage * pattern.pages)];
            for (int i = 0; i < pattern.rows.Length && i < rows.Length; i++)
            {
                var r = pattern.rows[i];
                rows[i] = new AgesMusPatternRow
                {
                    note = r.note, velocity = r.velocity, on_mask = r.on, tie_mask = r.tie,
                    flags = r.muted ? (uint)AgesMusicH.AGES_MUS_ROW_MUTED : 0u,
                };
            }
            uint flags = (uint)AgesMusicH.AGES_MUS_PATTERN_LOOP | (pattern.autoPage ? (uint)AgesMusicH.AGES_MUS_PATTERN_AUTO_PAGE : 0u);
            return Render(instrument, rows, (uint)Math.Max(1, pattern.pages), (uint)pattern.stepsPerPage, (int)pattern.step, flags, seconds);
        }

        static float[] Render(AgesInstrument instrument, AgesMusPatternRow[] rows, uint pages, uint steps, int stepUnit, uint flags, float seconds)
        {
            if (instrument == null) throw new ArgumentException("No instrument.");
            var handle = MusicSystem.Open();
            void* context = handle.Context;
            var samples = new List<(ulong id, NativeArrayHolder data)>();
            AgesMusPlayer player = default;
            bool song = false, inst = false, pat = false;
            int frames = (int)(seconds * Rate);
            var output = new float[frames * 2];
            try
            {
                var songDesc = new AgesMusSongDesc
                {
                    size = (uint)sizeof(AgesMusSongDesc), version = AgesMusicH.AGES_MUS_SONG_DESC_VERSION, default_bpm = 120,
                };
                AgesCore.Check(handle.Api.song_register(context, SongId, &songDesc), "song_register");
                song = true;

                var zones = new List<AgesMusZone>();
                foreach (var zone in instrument.zones)
                {
                    if (zone.clip == null) continue;
                    var managed = new float[zone.clip.samples * zone.clip.channels];
                    if (zone.clip.channels > 2 || managed.Length == 0 || !zone.clip.GetData(managed, 0))
                        throw new InvalidOperationException($"{zone.clip.name} needs 1 or 2 channels of readable data (load type Decompress On Load).");
                    var holder = new NativeArrayHolder(managed);
                    ulong sampleId = SampleBase + (ulong)samples.Count;
                    var sd = new AgesMusSampleDesc
                    {
                        size = (uint)sizeof(AgesMusSampleDesc), version = AgesMusicH.AGES_MUS_SAMPLE_DESC_VERSION,
                        frames = holder.Pointer, frame_count = (ulong)(managed.Length / zone.clip.channels),
                        channels = (uint)zone.clip.channels, sample_rate = (uint)zone.clip.frequency,
                        format = (int)AgesMusicH.AGES_MUS_PCM_F32, flags = (uint)AgesMusicH.AGES_MUS_REGISTER_RETAIN,
                    };
                    AgesCore.Check(handle.Api.sample_register(context, sampleId, &sd), "sample_register");
                    samples.Add((sampleId, holder));
                    zones.Add(new AgesMusZone
                    {
                        sample_id = sampleId, root_note = zone.rootNote, min_note = zone.minNote, max_note = zone.maxNote,
                        min_velocity = zone.minVelocity, max_velocity = zone.maxVelocity, gain_db = zone.gainDb, pan = zone.pan,
                        flags = (uint)AgesMusicH.AGES_MUS_ZONE_VELOCITY_GAIN | (zone.loop ? (uint)AgesMusicH.AGES_MUS_ZONE_LOOP : 0u),
                        loop_end = zone.loop ? (uint)zone.clip.samples : 0u, priority = 50,
                    });
                }
                var zoneArray = zones.ToArray();
                fixed (AgesMusZone* zp = zoneArray)
                {
                    var id = new AgesMusInstrumentDesc
                    {
                        size = (uint)sizeof(AgesMusInstrumentDesc), version = AgesMusicH.AGES_MUS_INSTRUMENT_DESC_VERSION,
                        zones = zp, zone_count = (uint)zoneArray.Length, volume_db = instrument.volumeDb,
                        bend_down_cents = -200, bend_up_cents = 200,
                    };
                    id.adsr_0 = new AgesMusAdsr
                    {
                        target = (int)AgesMusicH.AGES_MUS_MOD_VOLUME, flags = (uint)AgesMusicH.AGES_MUS_MOD_ENABLED,
                        attack = instrument.attack, decay = instrument.decay, sustain = instrument.sustain, release = instrument.release,
                    };
                    AgesCore.Check(handle.Api.instrument_register(context, InstrumentId, &id), "instrument_register");
                    inst = true;
                }
                fixed (AgesMusPatternRow* rp = rows)
                {
                    var pd = new AgesMusPatternDesc
                    {
                        size = (uint)sizeof(AgesMusPatternDesc), version = AgesMusicH.AGES_MUS_PATTERN_DESC_VERSION,
                        rows = rp, row_count = (uint)(rows.Length / (int)pages), page_count = pages,
                        steps_per_page = steps, step_unit = stepUnit, flags = flags,
                    };
                    AgesCore.Check(handle.Api.pattern_register(context, PatternId, &pd), "pattern_register");
                    pat = true;
                }

                var playerDesc = new AgesMusPlayerDesc
                {
                    size = (uint)sizeof(AgesMusPlayerDesc), version = AgesMusicH.AGES_MUS_PLAYER_DESC_VERSION,
                    song_id = SongId, sample_rate = Rate, flags = (uint)AgesMusicH.AGES_MUS_PLAYER_AUTOPLAY,
                };
                AgesCore.Check(handle.Api.player_create(context, &playerDesc, &player), "player_create");
                var owner = player;
                void Post(int kind, uint index, ulong bits)
                {
                    var c = new AgesMusCommand { player = owner, kind = kind, index = index, bits = bits };
                    AgesCore.Check(MusicSystem.Handle.Api.player_post(MusicSystem.Handle.Context, &c, 1), "player_post");
                }
                Post(AgesMusicH.AGES_MUS_CMD_BIND_SEQUENCE, 0, InstrumentId);
                Post(AgesMusicH.AGES_MUS_CMD_SET_PATTERN, 0, PatternId);

                var audio = new float[Block * 2];
                var events = new AgesMusEvent[64];
                var item = new AgesMusRenderItem[1];
                fixed (float* ap = audio)
                fixed (AgesMusEvent* ep = events)
                fixed (AgesMusRenderItem* ip = item)
                    for (int done = 0; done < frames; done += Block)
                    {
                        int n = Math.Min(Block, frames - done);
                        ip[0] = new AgesMusRenderItem { player = player, @out = ap, out_channels = 2 };
                        var packet = new AgesMusRenderPacket
                        {
                            size = (uint)sizeof(AgesMusRenderPacket), version = AgesMusicH.AGES_MUS_RENDER_PACKET_VERSION,
                            items = ip, events = ep, item_count = 1, frames = (uint)n, events_per_item = 64,
                        };
                        AgesCore.Check(handle.Api.render_range(context, &packet, 0, 1), "render_range");
                        AgesCore.Check(ip[0].status, "render item");
                        Array.Copy(audio, 0, output, done * 2, n * 2);
                    }
                return output;
            }
            finally
            {
                if (player.id != 0) handle.Api.player_destroy(context, player);
                if (pat) handle.Api.pattern_unregister(context, PatternId);
                if (inst) handle.Api.instrument_unregister(context, InstrumentId);
                foreach (var s in samples) { handle.Api.sample_unregister(context, s.id); s.data.Dispose(); }
                if (song) handle.Api.song_unregister(context, SongId);
            }
        }

        public static float Peak(float[] audio)
        {
            float peak = 0;
            foreach (float v in audio) peak = Mathf.Max(peak, Mathf.Abs(v));
            return peak;
        }

        /// <summary>Pinned PCM that stays put until the library has dropped it.</summary>
        sealed class NativeArrayHolder : IDisposable
        {
            readonly GCHandle _handle;
            public void* Pointer => (void*)_handle.AddrOfPinnedObject();
            public NativeArrayHolder(float[] data) => _handle = GCHandle.Alloc(data, GCHandleType.Pinned);
            public void Dispose() => _handle.Free();
        }
    }

    /// <summary>Plays a rendered buffer through a hidden source, in Edit mode and Play mode.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class MusicAudition
    {
        static AudioSource s_Source;

        public static void Play(float[] stereo)
        {
            if (s_Source == null)
            {
                var go = new GameObject("AGES music audition") { hideFlags = HideFlags.HideAndDontSave };
                s_Source = go.AddComponent<AudioSource>();
                s_Source.playOnAwake = false;
            }
            var old = s_Source.clip;
            s_Source.Stop();
            var clip = AudioClip.Create("AGES music audition", stereo.Length / 2, 2, MusicPreview.Rate, false);
            clip.SetData(stereo, 0);
            s_Source.clip = clip;
            s_Source.Play();
            if (old != null) UnityEngine.Object.DestroyImmediate(old);
        }

        public static void Stop()
        {
            if (s_Source != null) s_Source.Stop();
        }
    }
}
