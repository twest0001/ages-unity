// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The permanent audio shim (Native~/shim/ages_ag_shim.h). Besides ages_loader it
// is the only library C# imports (ARCHITECTURE section 5): Unity must load audio
// plugins itself, and the shim never hot-swaps.
using System.Runtime.InteropServices;

namespace Ages.Audiograph
{
    [StructLayout(LayoutKind.Sequential)]
    public struct ShimVoiceDesc
    {
        public uint size;
        public uint version;
        public AgesAgInstance instance;
        public uint sample_rate;
        public uint channels;
        public uint max_frames;
        public uint reserve_frames;
        public int bus;
        public uint render_flags;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct ShimEvent
    {
        public int voice;
        public int kind;
        public uint index;
        public int type;
        public ulong frame;
        public ulong bits;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct ShimStats
    {
        public uint size;
        public uint version;
        public uint voices;
        public uint events_dropped;
        public ulong callbacks;
        public ulong frames;
        public ulong render_ns_last;
        public ulong render_ns_max;
        public ulong render_ns_total;
        public ulong underruns;
        public ulong underrun_frames;
        public uint render_errors;
        public uint fence_state;
    }

    public static unsafe class AudioShim
    {
        public const string Library = "AudioPluginAgesGraph";
        public const int Version = 1;
        public const int MaxVoices = 512;
        public const int MaxBuses = 32;
        public const int Running = 0, Preroll = 1, Fenced = 2;

        const CallingConvention Cdecl = CallingConvention.Cdecl;

        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_version();
        [DllImport(Library, CallingConvention = Cdecl)] public static extern void ages_ag_shim_bind(void* api, void* ctx);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_voice_add(ShimVoiceDesc* desc);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_voice_remove(int voice);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_bus_assign(int voice, int bus);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_voice_gain(int voice, float gain);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_voice_status(int voice, int* status, ulong* frames);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern void ages_ag_shim_reset();
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_fence_preroll(uint reserveFrames);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_fence_close(uint timeoutMs);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_fence_open(uint* underrunFrames);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_fence_state();
        [DllImport(Library, CallingConvention = Cdecl)] public static extern uint ages_ag_shim_drain_events(ShimEvent* events, uint max);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_stats_get(ShimStats* stats);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern void ages_ag_shim_stats_reset();
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_render_voice(int voice, float* data, int frames, int channels);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_render_voice_into(int voice, float* data, int frames, int channels);
        [DllImport(Library, CallingConvention = Cdecl)] public static extern int ages_ag_shim_render_bus(int bus, float* data, int frames, int channels);

        public static ShimStats Stats()
        {
            var stats = new ShimStats { size = (uint)sizeof(ShimStats), version = 1 };
            ages_ag_shim_stats_get(&stats);
            return stats;
        }
    }
}
