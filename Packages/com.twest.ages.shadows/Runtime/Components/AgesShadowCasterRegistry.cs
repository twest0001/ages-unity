// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// IAgesVsmCasterRegistry over the native library: one native call per kind of
// change at the end of each sync, and the caster-instance buffer with its
// uploads recorded between the PRE and POST invalidation passes.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows
{
    public sealed unsafe class AgesShadowCasterRegistry : IAgesVsmCasterRegistry, IDisposable
    {
        const int Stride = 96;

        NativeArray<AgesVsmGpuInstance> _cpu; // latest records
        NativeArray<AgesVsmGpuInstance> _gpu; // what the buffer holds (PRE reads these)
        GraphicsBuffer _buffer;
        int _highWater;
        int _dirtyMin = int.MaxValue, _dirtyMax;
        bool _grown;

        // Free ranges sorted by start; ranges freed this frame wait until after PRE.
        readonly List<(int first, int count)> _free = new List<(int, int)>();
        readonly List<(int first, int count)> _pendingFree = new List<(int, int)>();

        readonly List<AgesVsmCaster> _updateIds = new List<AgesVsmCaster>();
        readonly List<AgesVsmCasterDesc> _updateDescs = new List<AgesVsmCasterDesc>();
        readonly List<AgesVsmCasterEvent> _events = new List<AgesVsmCasterEvent>();
        readonly List<AgesVsmCaster> _destroys = new List<AgesVsmCaster>();
        readonly Dictionary<ulong, (int first, int count)> _live = new Dictionary<ulong, (int, int)>();

        public int CasterCount => _live.Count;
        /// <summary>Records in use or freed below the high-water mark.</summary>
        public int InstanceCount => _highWater;
        public GraphicsBuffer Buffer => _buffer;
        public IEnumerable<ulong> Handles => _live.Keys;

        public AgesShadowCasterRegistry() => Grow(64);

        public void Dispose()
        {
            if (_cpu.IsCreated) _cpu.Dispose();
            if (_gpu.IsCreated) _gpu.Dispose();
            _buffer?.Dispose();
            _buffer = null;
            _live.Clear();
        }

        // ---- IAgesVsmCasterRegistry ---------------------------------------

        public AgesVsmCasterSlot Add(in AgesVsmCasterInfo info, int instanceCount)
        {
            if (instanceCount < 1) throw new ArgumentOutOfRangeException(nameof(instanceCount));
            int first = Allocate(instanceCount);
            var desc = Describe(info, first, instanceCount);
            AgesVsmCaster caster;
            var handle = Vsm.Handle;
            AgesCore.Check(handle.Api.caster_create(handle.Context, &desc, 1, &caster), "caster_create");
            _live[caster.id] = (first, instanceCount);
            return new AgesVsmCasterSlot(caster.id, first, instanceCount, PrimitiveIndex(caster.id));
        }

        public void Update(in AgesVsmCasterSlot slot, in AgesVsmCasterInfo info)
        {
            if (!_live.ContainsKey(slot.Handle)) return;
            _updateIds.Add(new AgesVsmCaster { id = slot.Handle });
            _updateDescs.Add(Describe(info, slot.FirstInstance, slot.InstanceCount));
        }

        public void Notify(in AgesVsmCasterSlot slot, AgesVsmCasterEventType evt)
        {
            if (!_live.ContainsKey(slot.Handle)) return;
            _events.Add(new AgesVsmCasterEvent { caster = new AgesVsmCaster { id = slot.Handle }, type = (int)evt });
        }

        public void Remove(in AgesVsmCasterSlot slot)
        {
            if (_live.TryGetValue(slot.Handle, out var range))
            {
                _live.Remove(slot.Handle);
                _destroys.Add(new AgesVsmCaster { id = slot.Handle });
                // Uploaded after PRE, which still reads the old record.
                UnsafeUtility.MemClear((byte*)_cpu.GetUnsafePtr() + (long)range.first * Stride, (long)range.count * Stride);
                Dirty(range.first, range.count);
                _pendingFree.Add(range);
            }
        }

        public void WriteInstances(in AgesVsmCasterSlot slot, ReadOnlySpan<AgesVsmGpuInstance> records)
        {
            if (!_live.ContainsKey(slot.Handle)) return;
            if (records.Length > slot.InstanceCount) throw new ArgumentException("more records than the slot holds");
            fixed (AgesVsmGpuInstance* src = records)
                UnsafeUtility.MemCpy((byte*)_cpu.GetUnsafePtr() + (long)slot.FirstInstance * Stride, src, (long)records.Length * Stride);
            Dirty(slot.FirstInstance, records.Length);
        }

        // ---- frame ---------------------------------------------------------

        /// <summary>Sends the batched changes to the library (before invalidation).</summary>
        public void Flush()
        {
            var handle = Vsm.Handle;
            if (_updateIds.Count > 0)
            {
                using var ids = ToArray(_updateIds);
                using var descs = ToArray(_updateDescs);
                AgesCore.Check(handle.Api.caster_update(handle.Context, (AgesVsmCaster*)ids.GetUnsafePtr(),
                    (AgesVsmCasterDesc*)descs.GetUnsafePtr(), (uint)ids.Length), "caster_update");
                _updateIds.Clear();
                _updateDescs.Clear();
            }
            if (_events.Count > 0)
            {
                using var events = ToArray(_events);
                AgesCore.Check(handle.Api.caster_notify(handle.Context, (AgesVsmCasterEvent*)events.GetUnsafePtr(), (uint)events.Length), "caster_notify");
                _events.Clear();
            }
            if (_destroys.Count > 0)
            {
                using var ids = ToArray(_destroys);
                AgesCore.Check(handle.Api.caster_destroy(handle.Context, (AgesVsmCaster*)ids.GetUnsafePtr(), (uint)ids.Length), "caster_destroy");
                _destroys.Clear();
            }
        }

        /// <summary>Destroys every caster (world shutdown).</summary>
        public void RemoveAll()
        {
            foreach (var id in _live.Keys) _destroys.Add(new AgesVsmCaster { id = id });
            _live.Clear();
            _updateIds.Clear();
            _updateDescs.Clear();
            _events.Clear();
            if (Vsm.Handle.IsAttached) Flush();
            _destroys.Clear();
        }

        class UploadData
        {
            public BufferHandle Buffer;
            public NativeArray<AgesVsmGpuInstance> Records;
            public int First, Count;
        }

        /// <summary>The CPU copy of the instance records, indexed like the buffer.</summary>
        public NativeArray<AgesVsmGpuInstance> Records => _cpu.GetSubArray(0, _highWater);

        /// <summary>The buffer for this frame's passes (take it before the PRE pass).</summary>
        public GraphicsBuffer Prepare()
        {
            // A grown buffer is filled right away with what the old one held: nothing
            // in flight reads it yet, and PRE must still see the old records.
            if (_grown)
            {
                _buffer.SetData(_gpu);
                _grown = false;
            }
            return _buffer;
        }

        /// <summary>Records this frame's changed records and releases freed ranges.</summary>
        public void RecordUpload(RenderGraph rg, BufferHandle handle)
        {
            if (_dirtyMax > _dirtyMin)
            {
                using var builder = rg.AddUnsafePass<UploadData>("AGES Shadows Casters", out var data);
                data.Buffer = handle;
                data.Records = _cpu;
                data.First = _dirtyMin;
                data.Count = _dirtyMax - _dirtyMin;
                builder.UseBuffer(handle, AccessFlags.Write);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (UploadData d, UnsafeGraphContext ctx) =>
                    ctx.cmd.SetBufferData(d.Buffer, d.Records, d.First, d.First, d.Count));
                NativeArray<AgesVsmGpuInstance>.Copy(_cpu, _dirtyMin, _gpu, _dirtyMin, _dirtyMax - _dirtyMin);
            }
            EndFrame();
        }

        /// <summary>Without a GPU upload (no page pipeline): keep the ranges moving.</summary>
        public void EndFrame()
        {
            _dirtyMin = int.MaxValue;
            _dirtyMax = 0;
            foreach (var r in _pendingFree) Release(r.first, r.count);
            _pendingFree.Clear();
        }

        // ---- internals -----------------------------------------------------

        static AgesVsmCasterDesc Describe(in AgesVsmCasterInfo info, int first, int count)
        {
            var d = new AgesVsmCasterDesc
            {
                size = (uint)sizeof(AgesVsmCasterDesc),
                version = AgesVsmH.AGES_VSM_CASTER_DESC_VERSION,
                first_instance = (uint)first,
                instance_count = (uint)count,
                flags = (uint)info.Flags,
                invalidation_mode = (int)info.Invalidation,
                bounds_radius = info.BoundsRadius,
            };
            d.bounds_center[0] = info.BoundsCenter.x;
            d.bounds_center[1] = info.BoundsCenter.y;
            d.bounds_center[2] = info.BoundsCenter.z;
            return d;
        }

        public static uint PrimitiveIndex(ulong handle) => (uint)(handle & 0xFFFFFFFFu) - 1u;

        static NativeArray<T> ToArray<T>(List<T> list) where T : unmanaged
        {
            var a = new NativeArray<T>(list.Count, Allocator.Temp, NativeArrayOptions.UninitializedMemory);
            for (int i = 0; i < list.Count; i++) a[i] = list[i];
            return a;
        }

        void Dirty(int first, int count)
        {
            _dirtyMin = Math.Min(_dirtyMin, first);
            _dirtyMax = Math.Max(_dirtyMax, first + count);
        }

        int Allocate(int count)
        {
            for (int i = 0; i < _free.Count; i++)
            {
                var r = _free[i];
                if (r.count < count) continue;
                if (r.count == count) _free.RemoveAt(i);
                else _free[i] = (r.first + count, r.count - count);
                return r.first;
            }
            int first = _highWater;
            _highWater += count;
            if (_highWater > _cpu.Length) Grow(_highWater);
            return first;
        }

        void Release(int first, int count)
        {
            int i = 0;
            while (i < _free.Count && _free[i].first < first) i++;
            _free.Insert(i, (first, count));
            if (i + 1 < _free.Count && first + count == _free[i + 1].first)
            {
                _free[i] = (first, count + _free[i + 1].count);
                _free.RemoveAt(i + 1);
            }
            if (i > 0 && _free[i - 1].first + _free[i - 1].count == _free[i].first)
            {
                _free[i - 1] = (_free[i - 1].first, _free[i - 1].count + _free[i].count);
                _free.RemoveAt(i);
            }
        }

        void Grow(int needed)
        {
            int capacity = Mathf.NextPowerOfTwo(Math.Max(64, needed));
            var cpu = new NativeArray<AgesVsmGpuInstance>(capacity, Allocator.Persistent);
            if (_cpu.IsCreated)
            {
                NativeArray<AgesVsmGpuInstance>.Copy(_cpu, cpu, _cpu.Length);
                _cpu.Dispose();
            }
            _cpu = cpu;
            var gpu = new NativeArray<AgesVsmGpuInstance>(capacity, Allocator.Persistent);
            if (_gpu.IsCreated)
            {
                NativeArray<AgesVsmGpuInstance>.Copy(_gpu, gpu, _gpu.Length);
                _gpu.Dispose();
            }
            _gpu = gpu;
            _buffer?.Dispose();
            _buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, capacity, Stride) { name = "_AgesVsmInstances" };
            _grown = true;
        }
    }
}
