// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Replay
{
    [Serializable]
    public struct ReplayClassDescription
    {
        [UnityEngine.Tooltip("Key that identifies the recorded object class.")]
        public ulong classKey;
        [UnityEngine.Tooltip("Name of the recorded object class.")]
        public string name;
        [UnityEngine.Tooltip("Channels the class records.")]
        public ReplayChannelDescription[] channels;
    }

    [Serializable]
    public struct ReplayChannelDescription
    {
        [UnityEngine.Tooltip("Hashed name of the channel.")]
        public uint nameId;
        [UnityEngine.Tooltip("What the channel stores: a transform, fixed-size bytes, or variable-size bytes.")]
        public ReplayChannelKind kind;
        [UnityEngine.Tooltip("Size in bytes of the channel's data.")]
        public int size;
        [UnityEngine.Tooltip("How playback fills in values between two recorded samples: hold, transform blend, or float blend.")]
        public ReplayInterp interp;
    }

    [Serializable]
    public struct ReplayMarkerDescription
    {
        [UnityEngine.Tooltip("Start and end of the marker in seconds of recording time.")]
        public double start, end;
        [UnityEngine.Tooltip("Name, group, and extra text of the marker.")]
        public string name, group, meta;
        [UnityEngine.Tooltip("Size in bytes of the data attached to the marker.")]
        public long dataSize;
    }

    /// <summary>Everything tools show about a replay file.</summary>
    [Serializable]
    public sealed class ReplayDescription
    {
        [UnityEngine.Tooltip("Version of the file format and of the compression codec.")]
        public int formatVersion, codecVersion;
        [UnityEngine.Tooltip("File state flags: whether it was finalized, is still recording, stores delta keyframes, or was recorded by a client.")]
        public bool finalized, live, deltaKeyframes, clientRecorded;
        [UnityEngine.Tooltip("Ticks per second of the recording, and the game protocol version.")]
        public int tickRate, gameProtocol;
        [UnityEngine.Tooltip("Start time, total length, and spacing of keyframes, in seconds.")]
        public double start, duration, keyframeInterval;
        [UnityEngine.Tooltip("When the file was created, in Unix milliseconds, and its size in bytes.")]
        public long createdUnixMs, fileSize;
        [UnityEngine.Tooltip("Friendly name of the recording and the game version that made it.")]
        public string friendlyName, gameVersion;
        [UnityEngine.Tooltip("Number of segments the file is split into.")]
        public int segmentCount;
        [UnityEngine.Tooltip("Key and value pairs saved with the recording.")]
        public ReplayMetadata[] metadata = Array.Empty<ReplayMetadata>();
        [UnityEngine.Tooltip("Times in seconds of the file's keyframes.")]
        public double[] keyframes = Array.Empty<double>();
        [UnityEngine.Tooltip("Markers saved in the recording.")]
        public ReplayMarkerDescription[] markers = Array.Empty<ReplayMarkerDescription>();
        /// <summary>Classes in keyframe 0 and the stream that followed it up to the end.</summary>
        [UnityEngine.Tooltip("Classes in keyframe 0 and the stream that followed it up to the end.")]
        public ReplayClassDescription[] classes = Array.Empty<ReplayClassDescription>();

        public DateTime Created => DateTimeOffset.FromUnixTimeMilliseconds(createdUnixMs).LocalDateTime;
    }

    /// <summary>Whole-file operations: inspect, describe, recover.</summary>
    public static unsafe class ReplayFile
    {
        public const string Extension = ".agrp";

        /// <summary>The summary and header, checked, without creating a player.</summary>
        public static AgesReplayInfo Inspect(byte[] data)
        {
            var system = ReplaySystem.Open();
            var info = new AgesReplayInfo { size = (uint)sizeof(AgesReplayInfo), version = AgesReplayH.AGES_REPLAY_INFO_VERSION };
            fixed (byte* p = data)
            {
                int r = system.Api.inspect(system.Context, p, (ulong)data.Length, &info);
                AgesHost.DrainLog();
                AgesCore.Check(r, "inspect");
            }
            return info;
        }

        /// <summary>A finalized copy of a crashed or still-live file (the torn tail is dropped).</summary>
        public static byte[] Recover(byte[] data)
        {
            var system = ReplaySystem.Open();
            var stream = new MemoryStream(data.Length);
            fixed (byte* p = data)
            {
                var pointer = (IntPtr)p;
                int r = ReplaySystem.WithWriter(stream, w => system.Api.recover(system.Context, (void*)pointer, (ulong)data.Length, w));
                AgesHost.DrainLog();
                AgesCore.Check(r, "recover");
            }
            return stream.ToArray();
        }

        /// <summary>
        /// Header, metadata, keyframes, markers and classes. Classes registered late are
        /// found by seeking to the end, which also checks the stream decodes. With
        /// <paramref name="full"/> false only the header and strings are read.
        /// </summary>
        public static ReplayDescription Describe(byte[] data, bool full = true)
        {
            var inspected = Inspect(data);
            var d = new ReplayDescription
            {
                formatVersion = (int)inspected.format_version,
                codecVersion = (int)inspected.codec_version,
                finalized = (inspected.file_flags & AgesReplayFormatH.AGES_REPLAY_FILEF_FINALIZED) != 0,
                live = (inspected.file_flags & AgesReplayFormatH.AGES_REPLAY_FILEF_LIVE) != 0,
                deltaKeyframes = (inspected.file_flags & AgesReplayFormatH.AGES_REPLAY_FILEF_DELTA_KEYFRAMES) != 0,
                clientRecorded = (inspected.file_flags & AgesReplayFormatH.AGES_REPLAY_FILEF_CLIENT_RECORDED) != 0,
                tickRate = (int)inspected.tick_rate,
                gameProtocol = (int)inspected.game_protocol,
                start = inspected.start_s,
                duration = inspected.duration_s,
                keyframeInterval = inspected.keyframe_interval_s,
                createdUnixMs = (long)inspected.created_unix_ms,
                fileSize = data.Length,
                segmentCount = (int)inspected.segment_count,
            };

            using (var player = new NativePlayer(new AgesReplayPlayerDesc { source = AgesReplayH.AGES_REPLAY_SOURCE_MEMORY }))
            {
                player.SetSourceMemory(data);
                for (int i = 0; i < 64 && player.State().state == AgesReplayH.AGES_REPLAY_PSTATE_LOADING; i++) player.Advance(0);
                var state = player.State();
                if (state.state == AgesReplayH.AGES_REPLAY_PSTATE_FAILED)
                    throw new InvalidDataException("the replay could not be read (see the console log)");
                // A live file's summary may lag behind its chunks; the player knows better.
                d.start = state.start_s;
                d.duration = Math.Max(d.duration, state.duration_s);

                d.friendlyName = player.Text(AgesReplayH.AGES_REPLAY_TEXT_HEADER_STRING, 0);
                d.gameVersion = player.Text(AgesReplayH.AGES_REPLAY_TEXT_HEADER_STRING, 1);
                var metadata = new List<ReplayMetadata>();
                for (uint i = 2; i + 1 < inspected.string_count; i += 2)
                    metadata.Add(new ReplayMetadata
                    {
                        key = player.Text(AgesReplayH.AGES_REPLAY_TEXT_HEADER_STRING, i),
                        value = player.Text(AgesReplayH.AGES_REPLAY_TEXT_HEADER_STRING, i + 1),
                    });
                d.metadata = metadata.ToArray();

                if (!full) return d; // header strings only, for lists

                for (int i = 0; i < 1024; i++)
                {
                    int r = player.Seek(d.start + d.duration);
                    if (r != AgesReplayH.AGES_REPLAY_PENDING) break;
                }

                var keyframes = new List<double>();
                player.KeyframeTimes(keyframes);
                d.keyframes = keyframes.ToArray();
                var markers = new List<ReplayMarker>();
                player.Markers(markers);
                d.markers = new ReplayMarkerDescription[markers.Count];
                for (int i = 0; i < markers.Count; i++)
                    d.markers[i] = new ReplayMarkerDescription
                    {
                        start = markers[i].Start, end = markers[i].End, name = markers[i].Name,
                        group = markers[i].Group, meta = markers[i].Meta, dataSize = (long)markers[i].DataSize,
                    };

                var classes = new List<ReplayClassDescription>();
                for (uint i = 0; player.TryGetClass(i, out var info, out var channels); i++)
                {
                    var c = new ReplayClassDescription
                    {
                        classKey = info.class_key,
                        name = player.Text(AgesReplayH.AGES_REPLAY_TEXT_CLASS_NAME, i),
                        channels = new ReplayChannelDescription[channels.Length],
                    };
                    for (int k = 0; k < channels.Length; k++)
                        c.channels[k] = new ReplayChannelDescription
                        {
                            nameId = channels[k].name_id,
                            kind = (ReplayChannelKind)channels[k].kind,
                            size = (int)channels[k].size,
                            interp = (ReplayInterp)channels[k].interp,
                        };
                    classes.Add(c);
                }
                d.classes = classes.ToArray();
            }
            return d;
        }
    }
}
