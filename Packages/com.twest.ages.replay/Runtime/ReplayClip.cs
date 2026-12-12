// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Replay
{
    /// <summary>
    /// Cuts a time range out of a replay by playing it and recording what plays.
    /// Times (to 1/120 s), keys, classes, events and markers are kept.
    /// </summary>
    public static unsafe class ReplayClip
    {
        sealed class MemorySink : IReplayOpSink
        {
            public readonly MemoryStream Stream = new MemoryStream();

            public void Apply(ulong offset, ReadOnlySpan<byte> data, uint kind)
            {
                Stream.Position = (long)offset;
                Stream.Write(data);
            }
        }

        struct Live
        {
            public ulong key;
            public uint slot, classIndex;
        }

        sealed class Copier : IDisposable
        {
            readonly NativePlayer _player;
            readonly NativeRecorder _recorder;
            readonly MemorySink _sink = new MemorySink();
            readonly Dictionary<uint, Live> _live = new Dictionary<uint, Live>();
            readonly Dictionary<uint, (uint index, AgesReplayChannelDesc[] channels)> _classes =
                new Dictionary<uint, (uint, AgesReplayChannelDesc[])>();
            NativeList<AgesReplayChange> _changes = new NativeList<AgesReplayChange>(64, Allocator.Persistent);
            NativeList<AgesReplayEventOut> _events = new NativeList<AgesReplayEventOut>(8, Allocator.Persistent);
            byte[] _value = new byte[4096];
            // Before the first frame: everything the player holds (a seek reports only what it changed).
            readonly Dictionary<uint, AgesReplayChange> _held = new Dictionary<uint, AgesReplayChange>();
            readonly List<(AgesReplayEventOut info, byte[] data)> _early = new List<(AgesReplayEventOut, byte[])>();
            uint _tick;
            double _last = double.NegativeInfinity;
            public int Frames;

            public Copier(NativePlayer player, NativeRecorder recorder)
            {
                _player = player;
                _recorder = recorder;
            }

            (uint index, AgesReplayChannelDesc[] channels) Class(uint playerIndex)
            {
                if (_classes.TryGetValue(playerIndex, out var c)) return c;
                if (!_player.TryGetClass(playerIndex, out var info, out var channels))
                    throw new InvalidDataException($"class {playerIndex} is missing from the replay");
                string name = _player.Text(AgesReplayH.AGES_REPLAY_TEXT_CLASS_NAME, playerIndex) ?? "";
                uint index;
                fixed (AgesReplayChannelDesc* p = channels)
                    index = _recorder.RegisterClass(info.class_key, name, p, channels.Length);
                c = (index, channels);
                _classes.Add(playerIndex, c);
                return c;
            }

            /// <summary>Call after every advance or seek that comes before the first frame.</summary>
            public void Hold(double from)
            {
                _player.Changes(_changes);
                for (int i = 0; i < _changes.Length; i++)
                {
                    var c = _changes[i];
                    if (c.kind == AgesReplayH.AGES_REPLAY_CHANGE_DESPAWN) _held.Remove(c.slot);
                    else _held[c.slot] = c;
                }
                _player.Events(_events);
                for (int i = 0; i < _events.Length; i++)
                {
                    var e = _events[i];
                    if (e.time_s < from - 1e-6) continue;
                    var data = new byte[e.size];
                    for (int b = 0; b < data.Length; b++) data[b] = ((byte*)e.data)[b];
                    _early.Add((e, data));
                }
            }

            /// <summary>The first frame: every held object with all its channels, parents before children.</summary>
            public void First(double time, double from)
            {
                Write(time, () =>
                {
                    var waiting = new List<AgesReplayChange>(_held.Values);
                    var keys = new HashSet<ulong>();
                    for (bool progress = true; progress && waiting.Count > 0;)
                    {
                        progress = false;
                        for (int i = 0; i < waiting.Count; i++)
                        {
                            var c = waiting[i];
                            if (c.parent_key != 0 && !keys.Contains(c.parent_key)) continue;
                            c.channel_mask = uint.MaxValue;
                            Apply(c);
                            keys.Add(c.key);
                            waiting.RemoveAt(i--);
                            progress = true;
                        }
                    }
                    foreach (var c in waiting) // the parent is gone
                    {
                        var orphan = c;
                        orphan.parent_key = 0;
                        orphan.channel_mask = uint.MaxValue;
                        Apply(orphan);
                    }
                    foreach (var (info, data) in _early)
                    {
                        var e = info;
                        fixed (byte* d = data)
                        {
                            e.data = d;
                            Event(e, from);
                        }
                    }
                });
            }

            /// <summary>Writes what the last advance changed as one frame at <paramref name="time"/>.</summary>
            public void Frame(double time, double from, bool force = false)
            {
                _player.Changes(_changes);
                _player.Events(_events);
                if (_changes.Length == 0 && _events.Length == 0 && !force) return;
                Write(time, () =>
                {
                    for (int i = 0; i < _changes.Length; i++) Apply(_changes[i]);
                    for (int i = 0; i < _events.Length; i++) Event(_events[i], from);
                });
            }

            void Write(double time, Action contents)
            {
                time = Math.Max(time, _last);
                _last = time;
                _recorder.BeginFrame(time, _tick++);
                try { contents(); }
                finally
                {
                    if (!_recorder.EndFrame()) throw new IOException("the clip did not fit in the recorder's memory budget");
                    _recorder.DrainOps(_sink);
                }
                Frames++;
            }

            void Event(in AgesReplayEventOut e, double from)
            {
                if (e.time_s < from - 1e-6) return;
                if (e.key != 0 && !(_live.TryGetValue(e.slot, out var l) && l.key == e.key)) return;
                var ev = new AgesReplayEvent
                {
                    key = e.key, data = e.data, name_id = e.name_id, size = e.size,
                    flags = (e.flags & AgesReplayH.AGES_REPLAY_EVOUTF_FAST_FORWARD) != 0
                        ? AgesReplayH.AGES_REPLAY_EVENTF_KEEP_ON_SEEK : 0u,
                };
                _recorder.AddEvents(&ev, 1);
            }

            void Apply(in AgesReplayChange change)
            {
                if (change.kind == AgesReplayH.AGES_REPLAY_CHANGE_DESPAWN)
                {
                    if (_live.TryGetValue(change.slot, out var gone))
                    {
                        _recorder.Despawn(gone.key);
                        _live.Remove(change.slot);
                    }
                    return;
                }
                var cls = Class(change.class_index);
                if (!_live.TryGetValue(change.slot, out var live) || live.key != change.key)
                {
                    if (live.key != 0) _recorder.Despawn(live.key);
                    live = new Live
                    {
                        key = change.key,
                        classIndex = cls.index,
                        slot = _recorder.Spawn(change.key, cls.index, change.owner, change.parent_key),
                    };
                    _live[change.slot] = live;
                }
                for (int c = 0; c < cls.channels.Length; c++)
                    if ((change.channel_mask & (1u << c)) != 0) CopyChannel(change.slot, live, (uint)c, cls.channels[c]);
            }

            void CopyChannel(uint from, in Live to, uint channel, in AgesReplayChannelDesc desc)
            {
                int size;
                fixed (byte* p = _value)
                {
                    int r = _player.ReadValue(from, channel, p, _value.Length, out size);
                    if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                    {
                        _value = new byte[Math.Max(size, _value.Length * 2)];
                        CopyChannel(from, to, channel, desc);
                        return;
                    }
                    if (r < 0) return;
                }
                uint slot = to.slot, n = (uint)size, empty = 0;
                fixed (byte* p = _value)
                {
                    bool variable = desc.kind == AgesReplayH.AGES_REPLAY_CHANNEL_VARBYTES;
                    var write = new AgesReplayChannelWrite
                    {
                        slots = &slot,
                        sizes = variable ? &n : null,
                        values = new AgesCview { data = size > 0 ? p : (byte*)&empty, count = 1, stride = Math.Max(1u, n) },
                        class_index = to.classIndex,
                        channel_index = channel,
                    };
                    AgesCore.Check(ReplaySystem.Handle.Api.write_channel(ReplaySystem.Handle.Context, _recorder.Handle, &write),
                                   "write_channel");
                }
            }

            public byte[] Finish()
            {
                _recorder.FinalizeRecording();
                _recorder.DrainOps(_sink);
                return _sink.Stream.ToArray();
            }

            public void Dispose()
            {
                _changes.Dispose();
                _events.Dispose();
            }
        }

        /// <summary>A new finalized replay holding [from, to] of <paramref name="data"/> (clamped to what it has).</summary>
        public static byte[] Extract(byte[] data, double from, double to)
        {
            var d = ReplayFile.Describe(data);
            double end = d.start + d.duration;
            from = Math.Max(d.start, Math.Min(from, end));
            to = Math.Max(from, Math.Min(to, end));
            int rate = Math.Max(120, d.tickRate * 2);

            var metadata = new (string, string)[d.metadata.Length];
            for (int i = 0; i < metadata.Length; i++) metadata[i] = (d.metadata[i].key, d.metadata[i].value);
            var options = new NativeRecorderOptions
            {
                Storage = AgesReplayH.AGES_REPLAY_STORAGE_FILE_OPS,
                Flags = d.deltaKeyframes ? AgesReplayH.AGES_REPLAY_RECF_DELTA_KEYFRAMES : 0u,
                KeyframeIntervalS = Math.Max(0.5, d.keyframeInterval),
                ChunkIntervalS = 1,
                FullKeyframeEvery = 6,
                TickRate = (uint)Math.Max(1, d.tickRate),
                GameProtocol = (uint)d.gameProtocol,
                MemoryBudgetBytes = 256ul << 20,
                CompressionLevel = 3,
                FriendlyName = d.friendlyName,
                GameVersion = d.gameVersion,
                Metadata = metadata,
            };

            using var player = new NativePlayer(new AgesReplayPlayerDesc
            {
                source = AgesReplayH.AGES_REPLAY_SOURCE_MEMORY,
                flags = AgesReplayH.AGES_REPLAY_PLAYF_NO_INTERP,
                memory_budget_bytes = 256ul << 20,
                max_fast_forward_ms = 600000, // one call, so no change is dropped between slices
            });
            player.SetSourceMemory(data);
            using var recorder = new NativeRecorder(options);
            using var copy = new Copier(player, recorder);

            for (int i = 0; i < 64; i++)
            {
                player.Advance(0);
                copy.Hold(from);
                if (player.State().state != AgesReplayH.AGES_REPLAY_PSTATE_LOADING) break;
            }
            for (int i = 0; i < 1024; i++)
            {
                int r = player.Seek(from);
                if (r < 0) AgesCore.Check(r, "seek");
                copy.Hold(from);
                if (r != AgesReplayH.AGES_REPLAY_PENDING) break;
            }
            double t = player.State().time_s;
            copy.First(t, from);
            double step = 1.0 / rate;
            for (long n = 1; t < to - 1e-9 && n < 100000000; n++)
            {
                double next = Math.Min(to, from + n * step);
                int r = player.Advance(Math.Max(0, next - player.State().time_s));
                if (r < 0) AgesCore.Check(r, "advance");
                t = next;
                copy.Frame(t, from, force: t >= to - 1e-9);
                if (r == AgesReplayH.AGES_REPLAY_ENDED) break;
            }

            var markers = new List<ReplayMarker>();
            player.Markers(markers);
            foreach (var m in markers)
                if (m.End >= from - 1e-6 && m.Start <= to + 1e-6)
                    recorder.SetMarker(m.Name, m.Group, m.Meta, player.MarkerData(m.Index) ?? Array.Empty<byte>(), m.Start, m.End);
            return copy.Finish();
        }
    }
}
