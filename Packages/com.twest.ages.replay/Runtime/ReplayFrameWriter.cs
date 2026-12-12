// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>Something that contributes objects and values to a recording.</summary>
    public interface IReplaySource
    {
        /// <summary>Recording starts: forget anything cached from an earlier recording.</summary>
        void BeginRecording(ReplayClassRegistry classes);
        /// <summary>One record tick: spawn, despawn and write through <paramref name="frame"/>.</summary>
        void Capture(ReplayFrameWriter frame);
        void EndRecording();
    }

    /// <summary>A source that also decides when record ticks happen (a network tick system).</summary>
    public interface IReplayClockSource : IReplaySource
    {
        /// <summary>False when this source cannot drive ticks right now; the recorder then self-ticks.</summary>
        bool DrivesTicks { get; }
        /// <summary>Calls <paramref name="tick"/>(time in seconds, tick number) until StopClock.</summary>
        void StartClock(Action<double, uint> tick);
        void StopClock();
    }

    /// <summary>Class registration (register_class), cached by class key.</summary>
    public sealed class ReplayClassRegistry
    {
        public struct Entry
        {
            public uint Index;
            public ulong Key;
            public string Name;
            public ReplayChannelLayout Layout;
        }

        readonly NativeRecorder _recorder;
        readonly Dictionary<ulong, Entry> _byKey = new Dictionary<ulong, Entry>();
        readonly List<Entry> _byIndex = new List<Entry>();

        internal ReplayClassRegistry(NativeRecorder recorder) => _recorder = recorder;

        public int Count => _byIndex.Count;
        public Entry this[uint index] => _byIndex[(int)index];
        public bool TryGet(ulong key, out Entry e) => _byKey.TryGetValue(key, out e);

        /// <summary>Registers a class once and returns its index. Allowed at any time.</summary>
        public uint Register(ulong classKey, string name, ReplayChannelLayout layout)
        {
            if (_byKey.TryGetValue(classKey, out var e)) return e.Index;
            e = new Entry { Index = _recorder.RegisterClass(classKey, name, layout), Key = classKey, Name = name, Layout = layout };
            _byKey.Add(classKey, e);
            while (_byIndex.Count <= e.Index) _byIndex.Add(default);
            _byIndex[(int)e.Index] = e;
            return e.Index;
        }
    }

    /// <summary>
    /// One frame being recorded. Fixed-size values are collected per (class, channel)
    /// and handed to the library by a Burst job; variable-size values go straight in.
    /// </summary>
    public sealed unsafe class ReplayFrameWriter : IDisposable
    {
        sealed class Batch
        {
            public uint classIndex, channel, flags;
            public int size;
            public NativeList<uint> slots;
            public NativeList<byte> values;
        }

        readonly NativeRecorder _recorder;
        public readonly ReplayClassRegistry Classes;
        readonly Dictionary<ulong, uint> _slots = new Dictionary<ulong, uint>();
        readonly Dictionary<ulong, Batch> _batches = new Dictionary<ulong, Batch>();
        readonly List<Batch> _batchList = new List<Batch>();
        NativeList<AgesReplayChannelWrite> _writes;

        internal ReplayFrameWriter(NativeRecorder recorder, ReplayClassRegistry classes)
        {
            _recorder = recorder;
            Classes = classes;
            _writes = new NativeList<AgesReplayChannelWrite>(16, Allocator.Persistent);
        }

        public double Time { get; internal set; }
        public uint Tick { get; internal set; }
        public int LiveObjects => _slots.Count;

        public bool TryGetSlot(ulong key, out uint slot) => _slots.TryGetValue(key, out slot);

        /// <summary>
        /// Records a new object. <paramref name="key"/> must be nonzero and unique among
        /// live objects of this recording. Write its channels in the same frame.
        /// </summary>
        public uint Spawn(ulong key, uint classIndex, uint owner = 0, ulong parentKey = 0)
        {
            uint slot = _recorder.Spawn(key, classIndex, owner, parentKey);
            _slots[key] = slot;
            return slot;
        }

        public void Despawn(ulong key)
        {
            if (!_slots.Remove(key)) return;
            _recorder.Despawn(key);
        }

        public static AgesTransform ToAges(Vector3 pos, Quaternion rot, Vector3 scale) => new AgesTransform
        {
            rot = new AgesQuat { x = rot.x, y = rot.y, z = rot.z, w = rot.w },
            pos = new AgesVec3 { x = pos.x, y = pos.y, z = pos.z },
            scale = new AgesVec3 { x = scale.x, y = scale.y, z = scale.z },
        };

        /// <summary>The world transform of <paramref name="t"/>.</summary>
        public static AgesTransform ToAges(Transform t)
        {
            t.GetPositionAndRotation(out var pos, out var rot);
            return ToAges(pos, rot, t.parent == null ? t.localScale : t.lossyScale);
        }

        public void WriteTransform(uint classIndex, uint channel, uint slot, in AgesTransform value, bool teleport = false)
        {
            var b = GetBatch(classIndex, channel, 48, teleport ? AgesReplayH.AGES_REPLAY_WRITEF_TELEPORT : 0u);
            b.slots.Add(slot);
            fixed (AgesTransform* p = &value) b.values.AddRange(p, sizeof(AgesTransform));
        }

        /// <summary>Writes a Bytes channel (exactly its size) or a VarBytes channel (up to it).</summary>
        public void WriteBytes(uint classIndex, uint channel, uint slot, ReadOnlySpan<byte> data)
        {
            var c = Classes[classIndex].Layout[(int)channel];
            if (c.kind == ReplayChannelKind.VarBytes)
            {
                if (data.Length > c.size)
                    throw new ArgumentException($"'{c.name}' holds at most {c.size} bytes, got {data.Length}");
                uint s = slot, n = (uint)data.Length, empty = 0;
                fixed (byte* p = data)
                {
                    var write = new AgesReplayChannelWrite
                    {
                        slots = &s,
                        sizes = &n,
                        values = new AgesCview { data = p != null ? p : (byte*)&empty, count = 1, stride = Math.Max(1u, n) },
                        class_index = classIndex,
                        channel_index = channel,
                    };
                    AgesCore.Check(ReplaySystem.Handle.Api.write_channel(ReplaySystem.Handle.Context, _recorder.Handle, &write),
                                   $"write_channel({c.name})");
                }
                return;
            }
            if (data.Length != c.size) throw new ArgumentException($"'{c.name}' is {c.size} bytes, got {data.Length}");
            var b = GetBatch(classIndex, channel, c.size, 0);
            b.slots.Add(slot);
            fixed (byte* p = data) b.values.AddRange(p, data.Length);
        }

        public void Write<T>(uint classIndex, uint channel, uint slot, in T value) where T : unmanaged
        {
            fixed (T* p = &value) WriteBytes(classIndex, channel, slot, new ReadOnlySpan<byte>(p, sizeof(T)));
        }

        Batch GetBatch(uint classIndex, uint channel, int size, uint flags)
        {
            ulong key = ((ulong)classIndex << 32) | (channel << 8) | flags;
            if (!_batches.TryGetValue(key, out var b))
            {
                b = new Batch
                {
                    classIndex = classIndex, channel = channel, flags = flags, size = size,
                    slots = new NativeList<uint>(32, Allocator.Persistent),
                    values = new NativeList<byte>(32 * size, Allocator.Persistent),
                };
                _batches.Add(key, b);
                _batchList.Add(b);
            }
            return b;
        }

        /// <summary>Hands the collected fixed-size values to the library (one job item per batch).</summary>
        internal void Flush()
        {
            _writes.Clear();
            foreach (var b in _batchList)
            {
                if (b.slots.Length == 0) continue;
                _writes.Add(new AgesReplayChannelWrite
                {
                    slots = b.slots.GetUnsafePtr(),
                    values = new AgesCview { data = b.values.GetUnsafePtr(), count = (ulong)b.slots.Length, stride = (uint)b.size },
                    class_index = b.classIndex,
                    channel_index = b.channel,
                    flags = b.flags,
                });
            }
            if (_writes.Length > 0)
            {
                var results = new NativeArray<int>(_writes.Length, Allocator.TempJob);
                new WriteJob { recorder = _recorder.Handle, writes = _writes.AsArray(), results = results }
                    .Schedule(_writes.Length, 1).Complete();
                int bad = 0;
                for (int i = 0; i < results.Length; i++) bad = Math.Min(bad, results[i]);
                results.Dispose();
                AgesCore.Check(bad, "write_channel");
            }
            foreach (var b in _batchList)
            {
                b.slots.Clear();
                b.values.Clear();
            }
        }

        [BurstCompile]
        struct WriteJob : IJobParallelFor
        {
            public AgesReplayRecorder recorder;
            [ReadOnly] public NativeArray<AgesReplayChannelWrite> writes;
            public NativeArray<int> results;

            public void Execute(int i)
            {
                ref var slot = ref ReplayShared.Slot.Data;
                var write = writes[i];
                results[i] = slot.api.write_channel(slot.ctx, recorder, &write);
            }
        }

        public void Dispose()
        {
            foreach (var b in _batchList)
            {
                b.slots.Dispose();
                b.values.Dispose();
            }
            _batchList.Clear();
            _batches.Clear();
            if (_writes.IsCreated) _writes.Dispose();
        }
    }
}
