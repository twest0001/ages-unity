// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Music.Tests
{
    /// <summary>
    /// A generated MIDI song played offline through the library reports the beats
    /// where they belong:
    ///   -executeMethod Ages.Music.Tests.ValidatePlayback.Run
    /// </summary>
    public static class ValidatePlayback
    {
        public static void Run()
        {
            int failures = Check();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Run the check and print the result line; returns the number of failures.</summary>
        public static int Check()
        {
            string problem;
            try { problem = Play(); }
            catch (Exception e) { problem = e.ToString(); }
            Debug.Log(problem == null ? "AGES-PASS music playback" : $"AGES-FAIL music playback | {problem}");
            return problem == null ? 0 : 1;
        }

        // Format 0, 960 ticks per quarter, 140 bpm, two bars of quarter notes.
        internal static byte[] Midi()
        {
            var track = new List<byte> { 0x00, 0xFF, 0x51, 0x03, 0x06, 0x8A, 0x1B };
            for (int i = 0; i < 8; i++)
            {
                byte note = (byte)(60 + i);
                track.AddRange(new byte[] { 0x00, 0x90, note, 100, 0x87, 0x40, 0x80, note, 0 });
            }
            track.AddRange(new byte[] { 0x00, 0xFF, 0x2F, 0x00 });
            var file = new List<byte>
            {
                (byte)'M', (byte)'T', (byte)'h', (byte)'d', 0, 0, 0, 6, 0, 0, 0, 1, 0x03, 0xC0,
                (byte)'M', (byte)'T', (byte)'r', (byte)'k', 0, 0, (byte)(track.Count >> 8), (byte)track.Count,
            };
            file.AddRange(track);
            return file.ToArray();
        }

        // Null when the beats of the first two seconds are 1:1 to 2:1.
        static unsafe string Play()
        {
            const int Rate = 48000, Block = 1024, Capacity = 256;
            var song = ScriptableObject.CreateInstance<AgesSong>();
            song.Midi = Midi();
            song.loop = true;
            // A world already in the open scene is the user's: leave it there.
            bool ownWorld = UnityEngine.Object.FindAnyObjectByType<AgesMusicWorld>() == null;
            var world = AgesMusicWorld.Instance;
            var audio = new NativeArray<float>(Block * 2, Allocator.Persistent);
            var events = new NativeArray<AgesMusEvent>(Capacity, Allocator.Persistent);
            var item = new NativeArray<AgesMusRenderItem>(1, Allocator.Persistent);
            AgesMusPlayer player = default;
            try
            {
                ulong id = world.Register(song);
                ref AgesMusApi api = ref MusicSystem.Handle.Api;
                void* context = MusicSystem.Handle.Context;
                var desc = new AgesMusPlayerDesc
                {
                    size = (uint)sizeof(AgesMusPlayerDesc),
                    version = AgesMusicH.AGES_MUS_PLAYER_DESC_VERSION,
                    song_id = id,
                    sample_rate = Rate,
                    flags = (uint)AgesMusicH.AGES_MUS_PLAYER_AUTOPLAY,
                };
                AgesCore.Check(api.player_create(context, &desc, &player), "player_create");

                var beats = new List<string>();
                for (int done = 0; done < 2 * Rate; done += Block)
                {
                    int frames = Math.Min(Block, 2 * Rate - done);
                    *(AgesMusRenderItem*)item.GetUnsafePtr() = new AgesMusRenderItem
                    {
                        player = player,
                        @out = (float*)audio.GetUnsafePtr(),
                        out_channels = 2,
                    };
                    var packet = new AgesMusRenderPacket
                    {
                        size = (uint)sizeof(AgesMusRenderPacket),
                        version = AgesMusicH.AGES_MUS_RENDER_PACKET_VERSION,
                        items = (AgesMusRenderItem*)item.GetUnsafePtr(),
                        events = (AgesMusEvent*)events.GetUnsafePtr(),
                        item_count = 1,
                        frames = (uint)frames,
                        events_per_item = Capacity,
                    };
                    AgesCore.Check(api.render_range(context, &packet, 0, 1), "render_range");
                    AgesCore.Check(item[0].status, "render item");
                    int count = (int)Math.Min(item[0].event_count, (uint)Capacity);
                    for (int i = 0; i < count; i++)
                        if (events[i].kind == AgesMusicH.AGES_MUS_EVENT_BEAT)
                            beats.Add($"{events[i].bits}:{events[i].index}");
                }
                string got = string.Join(" ", beats);
                return got == "1:1 1:2 1:3 1:4 2:1" ? null : $"beats were '{got}'";
            }
            finally
            {
                if (player.id != 0) MusicSystem.Handle.Api.player_destroy(MusicSystem.Handle.Context, player);
                audio.Dispose();
                events.Dispose();
                item.Dispose();
                if (ownWorld)
                {
                    world.Shutdown();
                    UnityEngine.Object.DestroyImmediate(world.gameObject);
                }
                UnityEngine.Object.DestroyImmediate(song);
            }
        }
    }
}
