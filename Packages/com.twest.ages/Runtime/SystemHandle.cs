// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using Unity.Burst;
using Unity.Jobs;
using UnityEngine;

namespace Ages
{
    /// <summary>What a Burst job reads to call a system: its function table and context.</summary>
    public unsafe struct ApiSlot<TApi> where TApi : unmanaged
    {
        public TApi api;
        public void* ctx;
        public uint generation;
    }

    /// <summary>
    /// The host side of one system library: the loader slot, the cached binding and
    /// the jobs that touch it. One instance per system name.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public abstract unsafe class SystemHandle
    {
        static readonly Dictionary<string, SystemHandle> s_All = new Dictionary<string, SystemHandle>();
        public static IEnumerable<SystemHandle> All => s_All.Values;
        public static SystemHandle Find(string name) => s_All.TryGetValue(name, out var h) ? h : null;

        public readonly string Name;     // desc->name, e.g. "sobj"
        public readonly string Package;  // package that ships the binary
        readonly uint _apiMajor;
        void* _plugin;
        AgesLoaderBinding _binding;
        JobHandle _dependency;
        int _work;
        int _epoch;
        static int s_Epochs;

        protected SystemHandle(string name, string package, uint apiMajor)
        {
            Name = name;
            Package = package;
            _apiMajor = apiMajor;
            s_All[name] = this;
        }

        /// <summary>Raised after Close(): whatever was registered with the library is gone.</summary>
        public event Action Closed;

        public bool IsAttached => _plugin != null;
        public uint Generation => _binding.generation;

        /// <summary>
        /// Changes whenever the context or the function table may have changed: on open,
        /// attach, every hot swap and close. Never repeats within a process (unlike
        /// Generation, which restarts when a library is closed and opened again).
        /// Anything that keeps a copy of Api or Context stores this beside it and checks
        /// IsCurrent before calling: a swap replaces the context and unloads the old image.
        /// </summary>
        public int Epoch => _epoch;

        /// <summary>True when a copy taken at `epoch` still names the loaded image and its context.</summary>
        public bool IsCurrent(int epoch) => epoch != 0 && IsAttached && epoch == _epoch;

        /// <summary>Raised after the binding changed (a committed hot swap): copies of Api and Context are stale.</summary>
        public event Action Rebound;
        public void* Context => _binding.ctx;
        public AgesPluginDesc* Desc => _binding.desc;
        public string BuildId => IsAttached ? AgesCore.FromUtf8(_binding.desc->build_id) : "";
        internal void* Plugin => _plugin;

        /// <summary>Attaches to an already-open library (e.g. after a domain reload), or opens it.</summary>
        public void Open(string path = null)
        {
            if (IsAttached) return;
            if (TryAttach()) return;
            path = path ?? SystemPaths.Resolve(this);
            void* plugin;
            fixed (byte* n = AgesCore.Utf8(Name))
            fixed (byte* p = AgesCore.Utf8(path))
            {
                int r = AgesLoaderNative.ages_loader_open(n, p, &plugin);
                AgesHost.DrainLog();
                AgesCore.Check(r, $"ages_loader_open({Name}, {path})");
            }
            _plugin = plugin;
            Refresh();
#if UNITY_EDITOR
            HotSwap.Remember(this, path);
#endif
        }

        /// <summary>ages_loader_find: never opens or re-initialises anything.</summary>
        public bool TryAttach()
        {
            if (IsAttached) return true;
            AgesHost.EnsureInitialized();
            void* plugin;
            fixed (byte* n = AgesCore.Utf8(Name))
                if (AgesLoaderNative.ages_loader_find(n, &plugin) < 0)
                    return false;
            _plugin = plugin;
            Refresh();
            return true;
        }

        /// <summary>Re-reads the binding; call after the generation may have changed.</summary>
        public void Refresh()
        {
            var b = new AgesLoaderBinding { size = (uint)sizeof(AgesLoaderBinding) };
            AgesCore.Check(AgesLoaderNative.ages_loader_get(_plugin, &b), $"ages_loader_get({Name})");
            if (b.desc->api_major != _apiMajor)
                throw new InvalidOperationException($"ages_{Name} has API {b.desc->api_major}, the binding was generated for {_apiMajor}");
            Store(b);
            bool changed = _epoch == 0 || b.ctx != _binding.ctx || b.api != _binding.api || b.generation != _binding.generation;
            _binding = b;
            if (!changed) return;
            _epoch = Interlocked.Increment(ref s_Epochs);
            if (Rebound == null) return;
            foreach (Action handler in Rebound.GetInvocationList())
            {
                try { handler(); }
                catch (Exception e) { Debug.LogException(e); } // a listener never aborts a swap
            }
        }

        protected abstract void Store(in AgesLoaderBinding binding);
        protected abstract void ClearSlot();

        public AgesLoaderStats Stats()
        {
            var s = new AgesLoaderStats { size = (uint)sizeof(AgesLoaderStats) };
            AgesCore.Check(AgesLoaderNative.ages_loader_stats_get(_plugin, &s), "ages_loader_stats_get");
            return s;
        }

        /// <summary>Registers a job that calls into this library.</summary>
        public void AddDependency(JobHandle job) => _dependency = JobHandle.CombineDependencies(_dependency, job);

        /// <summary>Completes every registered job. Required before MAIN calls and swaps.</summary>
        public void Complete()
        {
            _dependency.Complete();
            _dependency = default;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        /// <summary>Long-running calls into this library that are not tracked jobs.</summary>
        public int WorkInFlight => Volatile.Read(ref _work);

        /// <summary>
        /// Marks a call that outlives the frame (e.g. an EXEC_PARALLEL operation in a
        /// Task): hot-swaps of this system wait until the matching EndWork. Call it
        /// on the main thread before the work starts; EndWork may run on any thread.
        /// </summary>
        public void BeginWork() => Interlocked.Increment(ref _work);

        public void EndWork()
        {
            if (Interlocked.Decrement(ref _work) >= 0) return;
            Interlocked.Increment(ref _work);
            throw new InvalidOperationException($"ages_{Name}: EndWork without BeginWork");
        }

        /// <summary>The library's whole state blob (ages_plugin.h).</summary>
        public byte[] SaveState()
        {
            Complete();
            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                AgesCore.Check(_binding.desc->state_save(_binding.ctx, &writer), $"state_save({Name})");
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        /// <summary>Shuts the library down and unloads it. Cached handle ids become invalid.</summary>
        public void Close()
        {
            if (!IsAttached) return;
            Complete();
            ClearSlot();
            int r = AgesLoaderNative.ages_loader_close(_plugin);
            _plugin = null;
            _binding = default;
            _epoch = Interlocked.Increment(ref s_Epochs);
            AgesHost.DrainLog();
            Closed?.Invoke();
            AgesCore.Check(r, $"ages_loader_close({Name})");
        }
    }

    public sealed unsafe class SystemHandle<TApi> : SystemHandle where TApi : unmanaged
    {
        readonly SharedStatic<ApiSlot<TApi>> _slot;

        public SystemHandle(string name, string package, uint apiMajor, SharedStatic<ApiSlot<TApi>> slot)
            : base(name, package, apiMajor) => _slot = slot;

        /// <summary>The current function table. Take it again after a swap.</summary>
        public ref TApi Api => ref _slot.Data.api;

        protected override void Store(in AgesLoaderBinding b)
        {
            uint size = *(uint*)b.api;
            if (size < sizeof(TApi))
                throw new InvalidOperationException($"ages_{Name}'s function table is {size} bytes, the binding needs {sizeof(TApi)}");
            _slot.Data = new ApiSlot<TApi> { api = *(TApi*)b.api, ctx = b.ctx, generation = b.generation };
        }

        protected override void ClearSlot() => _slot.Data = default;
    }
}
