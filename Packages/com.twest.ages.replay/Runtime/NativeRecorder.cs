// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Ages.Replay
{
    /// <summary>What a new recorder is created with (ages_replay_recorder_desc).</summary>
    public struct NativeRecorderOptions
    {
        public uint Storage;
        public uint Flags;
        public double KeyframeIntervalS;
        public double ChunkIntervalS;
        public double RingSeconds;
        public uint FullKeyframeEvery;
        public uint TickRate;
        public uint GameProtocol;
        public uint MaxObjects;
        public ulong MemoryBudgetBytes;
        public int CompressionLevel;
        public string FriendlyName;
        public string GameVersion;
        public (string key, string value)[] Metadata;
    }

    /// <summary>One native recorder: owns the handle and checks every result. Main thread only.</summary>
    public sealed unsafe class NativeRecorder : IDisposable
    {
        AgesReplayRecorder _handle;
        bool _inFrame;

        public AgesReplayRecorder Handle => _handle;
        public bool IsAlive => _handle.id != 0 && ReplaySystem.Handle.IsAttached;
        public bool InFrame => _inFrame;
        public readonly uint Storage;

        static SystemHandle<AgesReplayApi> System => ReplaySystem.Handle;
        static void* Ctx => System.Context;

        public NativeRecorder(in NativeRecorderOptions o)
        {
            ReplaySystem.Open();
            Storage = o.Storage;
            var name = AgesCore.Utf8(Clip(o.FriendlyName, 127));
            var version = AgesCore.Utf8(Clip(o.GameVersion, 255));
            int kvCount = Math.Min(o.Metadata?.Length ?? 0, 256);
            var strings = new NativeList<byte>(Allocator.Temp);
            var offsets = new int[kvCount * 2];
            for (int i = 0; i < kvCount; i++)
            {
                offsets[i * 2] = Append(strings, Clip(o.Metadata[i].key, 255));
                offsets[i * 2 + 1] = Append(strings, Clip(o.Metadata[i].value, 255));
            }
            var kv = new NativeArray<AgesReplayKv>(Math.Max(1, kvCount), Allocator.Temp);
            for (int i = 0; i < kvCount; i++)
                kv[i] = new AgesReplayKv
                {
                    key = (byte*)strings.GetUnsafePtr() + offsets[i * 2],
                    value = (byte*)strings.GetUnsafePtr() + offsets[i * 2 + 1],
                };

            fixed (byte* pName = name)
            fixed (byte* pVersion = version)
            {
                var desc = new AgesReplayRecorderDesc
                {
                    size = (uint)sizeof(AgesReplayRecorderDesc),
                    version = AgesReplayH.AGES_REPLAY_RECORDER_DESC_VERSION,
                    storage = o.Storage,
                    flags = o.Flags,
                    keyframe_interval_s = o.KeyframeIntervalS,
                    chunk_interval_s = o.ChunkIntervalS,
                    ring_seconds = o.RingSeconds,
                    full_keyframe_every = o.FullKeyframeEvery,
                    tick_rate = o.TickRate,
                    game_protocol = o.GameProtocol,
                    max_objects = o.MaxObjects,
                    memory_budget_bytes = o.MemoryBudgetBytes,
                    created_unix_ms = (ulong)DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(),
                    friendly_name = pName,
                    game_version = pVersion,
                    metadata = (AgesReplayKv*)kv.GetUnsafePtr(),
                    metadata_count = (uint)kvCount,
                    compression_level = o.CompressionLevel,
                };
                var guid = Guid.NewGuid().ToByteArray();
                for (int i = 0; i < 16; i++) desc.guid[i] = guid[i];
                AgesReplayRecorder h;
                AgesCore.Check(System.Api.create_recorder(Ctx, &desc, &h), "create_recorder");
                _handle = h;
            }
            strings.Dispose();
            kv.Dispose();
            ReplaySystem.LiveRecorders++;
            AgesHost.DrainLog();
        }

        static string Clip(string s, int maxBytes)
        {
            s = s ?? "";
            while (global::System.Text.Encoding.UTF8.GetByteCount(s) > maxBytes) s = s.Substring(0, s.Length - 1);
            return s;
        }

        static int Append(NativeList<byte> to, string s)
        {
            int at = to.Length;
            foreach (byte b in global::System.Text.Encoding.UTF8.GetBytes(s)) to.Add(b);
            to.Add(0);
            return at;
        }

        public uint RegisterClass(ulong classKey, string name, ReplayChannelLayout layout)
        {
            var channels = stackalloc AgesReplayChannelDesc[(int)AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS];
            layout.Fill(channels);
            return RegisterClass(classKey, name, channels, layout.Count);
        }

        /// <summary>The same from channel descriptors, as a player reports them.</summary>
        internal uint RegisterClass(ulong classKey, string name, AgesReplayChannelDesc* channels, int count)
        {
            var utf8 = AgesCore.Utf8(Clip(name, 255));
            fixed (byte* n = utf8)
            {
                var desc = new AgesReplayClassDesc
                {
                    size = (uint)sizeof(AgesReplayClassDesc),
                    version = AgesReplayH.AGES_REPLAY_CLASS_DESC_VERSION,
                    class_key = classKey,
                    name = n,
                    channels = channels,
                    channel_count = (uint)count,
                };
                uint index;
                int r = System.Api.register_class(Ctx, _handle, &desc, &index);
                AgesHost.DrainLog();
                AgesCore.Check(r, $"register_class({name}, key {classKey:x})");
                return index;
            }
        }

        public void BeginFrame(double time, uint tick)
        {
            AgesCore.Check(System.Api.begin_frame(Ctx, _handle, time, tick), "begin_frame");
            _inFrame = true;
        }

        public uint Spawn(ulong key, uint classIndex, uint owner, ulong parentKey)
        {
            var item = new AgesReplaySpawn { key = key, parent_key = parentKey, class_index = classIndex, owner = owner };
            uint slot;
            AgesCore.Check(System.Api.spawn(Ctx, _handle, &item, 1, &slot), $"spawn(key {key})");
            return slot;
        }

        public void Despawn(ulong key) => AgesCore.Check(System.Api.despawn(Ctx, _handle, &key, 1), $"despawn(key {key})");

        public void AddEvents(AgesReplayEvent* events, uint count) =>
            AgesCore.Check(System.Api.add_events(Ctx, _handle, events, count), "add_events");

        public void BeginSegment(string name)
        {
            fixed (byte* n = AgesCore.Utf8(Clip(name, 255)))
                AgesCore.Check(System.Api.begin_segment(Ctx, _handle, n), "begin_segment");
        }

        public void RequestKeyframe(bool full) =>
            AgesCore.Check(System.Api.request_keyframe(Ctx, _handle, full ? 1u : 0u), "request_keyframe");

        /// <summary>
        /// Closes the frame, encodes it (as jobs when the recorder has enough blocks to be
        /// worth it) and commits. Returns false if the recorder refused the frame because
        /// its memory budget is spent; staged values then go into the next accepted frame.
        /// </summary>
        public bool EndFrame()
        {
            uint jobs;
            int r = System.Api.end_frame(Ctx, _handle, 0, &jobs);
            if (r == AgesAbiH.AGES_ERR_OUT_OF_MEMORY)
            {
                _inFrame = false;
                AgesHost.DrainLog();
                return false;
            }
            AgesCore.Check(r, "end_frame");
            if (jobs > 1)
                new EncodeJob { recorder = _handle }.Schedule((int)jobs, 1).Complete();
            else if (jobs == 1)
                AgesCore.Check(System.Api.encode_range(Ctx, _handle, 0, 1, 0), "encode_range");
            r = System.Api.commit_frame(Ctx, _handle);
            _inFrame = false;
            AgesCore.Check(r, "commit_frame");
            return true;
        }

        [BurstCompile]
        struct EncodeJob : IJobParallelFor
        {
            public AgesReplayRecorder recorder;

            public void Execute(int i)
            {
                ref var slot = ref ReplayShared.Slot.Data;
                // The loader's host has one worker index; encode_range only range-checks it.
                slot.api.encode_range(slot.ctx, recorder, (uint)i, (uint)i + 1, 0);
            }
        }

        public void SetMarker(string name, string group, string meta, ReadOnlySpan<byte> data, double start, double end)
        {
            fixed (byte* n = AgesCore.Utf8(Clip(name, 255)))
            fixed (byte* g = AgesCore.Utf8(Clip(group, 255)))
            fixed (byte* m = AgesCore.Utf8(Clip(meta, 255)))
            fixed (byte* d = data)
            {
                var marker = new AgesReplayMarkerDesc
                {
                    size = (uint)sizeof(AgesReplayMarkerDesc),
                    version = AgesReplayH.AGES_REPLAY_MARKER_DESC_VERSION,
                    name = n,
                    group = g,
                    meta = m,
                    data = d,
                    data_size = (ulong)data.Length,
                    time_start_s = start,
                    time_end_s = end,
                };
                AgesCore.Check(System.Api.set_marker(Ctx, _handle, &marker), $"set_marker({name})");
            }
        }

        /// <summary>Hands every pending write op to <paramref name="sink"/>, in order. FILE_OPS only.</summary>
        public void DrainOps(IReplayOpSink sink)
        {
            if (Storage != AgesReplayH.AGES_REPLAY_STORAGE_FILE_OPS) return;
            uint count = 0;
            int r = System.Api.drain_ops(Ctx, _handle, null, 0, &count);
            if (r == AgesAbiH.AGES_OK && count == 0) return;
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "drain_ops");
            var ops = new NativeArray<AgesReplayWriteOp>((int)count, Allocator.Temp);
            var p = (AgesReplayWriteOp*)ops.GetUnsafePtr();
            AgesCore.Check(System.Api.drain_ops(Ctx, _handle, p, count, &count), "drain_ops");
            for (int i = 0; i < count; i++)
                sink.Apply(p[i].offset, new ReadOnlySpan<byte>(p[i].data, checked((int)p[i].size)), p[i].kind);
            ops.Dispose();
        }

        public void FinalizeRecording()
        {
            int r = System.Api.finalize(Ctx, _handle);
            AgesHost.DrainLog();
            AgesCore.Check(r, "finalize");
        }

        /// <summary>A standalone finalized file of [from, to] (clamped to what the recorder holds).</summary>
        public byte[] Snapshot(double from, double to)
        {
            var stream = new MemoryStream();
            var h = _handle;
            int r = ReplaySystem.WithWriter(stream, w => ReplaySystem.Handle.Api.snapshot(ReplaySystem.Handle.Context, h, from, to, w));
            AgesHost.DrainLog();
            AgesCore.Check(r, "snapshot");
            return stream.ToArray();
        }

        public AgesReplayRecorderStats Stats()
        {
            var s = new AgesReplayRecorderStats
            {
                size = (uint)sizeof(AgesReplayRecorderStats),
                version = AgesReplayH.AGES_REPLAY_RECORDER_STATS_VERSION,
            };
            AgesCore.Check(System.Api.get_recorder_stats(Ctx, _handle, &s), "get_recorder_stats");
            return s;
        }

        public void Dispose()
        {
            if (_handle.id == 0) return;
            if (ReplaySystem.Handle.IsAttached)
            {
                System.Api.destroy_recorder(Ctx, _handle);
                ReplaySystem.LiveRecorders--;
                AgesHost.DrainLog();
            }
            _handle = default;
        }
    }

    /// <summary>Receives a recorder's write ops. The bytes are only valid during the call.</summary>
    public interface IReplayOpSink
    {
        void Apply(ulong offset, ReadOnlySpan<byte> data, uint kind);
    }
}
