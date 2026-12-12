// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Runtime.InteropServices;
using Unity.Burst;

namespace Ages.Samples.AnimSpike
{
    /// <summary>Mirrors ages_spike_frame (native/tests/anim_spike/spike.h).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public unsafe struct SpikeFrame
    {
        public AgesTransform* src;
        public AgesTransform* dst;
        public AgesTransform* from;
        public uint boneCount;
        public uint characterCount;
        public float time;
        public float duration;
    }

    /// <summary>Mirrors ages_spike_api.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public unsafe struct SpikeApi
    {
        public uint size;
        public uint version;
        public delegate* unmanaged[Cdecl]<void*, SpikeFrame*, uint, uint, uint, void> processRange;
        public delegate* unmanaged[Cdecl]<void*, SpikeFrame*, uint, uint, uint, void> sampleRange;
    }

    /// <summary>The stub library, bound exactly as a real system is (SystemHandle + SharedStatic).</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class SpikeNative
    {
        struct Key { }
        public static readonly SharedStatic<ApiSlot<SpikeApi>> Slot = SharedStatic<ApiSlot<SpikeApi>>.GetOrCreate<Key>();

        public static SystemHandle<SpikeApi> Open(string path)
        {
            var handle = new SystemHandle<SpikeApi>("animspike", "com.twest.ages", 1, Slot);
            handle.Open(path);
            return handle;
        }
    }
}
