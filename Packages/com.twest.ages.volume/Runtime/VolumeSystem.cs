// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Burst;
using UnityEngine;

namespace Ages.Volumetrics
{
    /// <summary>One loaded volume library: its function table and context.</summary>
    public unsafe struct VolumeBackend
    {
        public AgesVolumeApi api;
        public void* ctx;
        public uint generation;
        /// <summary>SystemHandle.Epoch when this copy was taken; 0 for a backend the loader does not manage.</summary>
        public int epoch;
        /// <summary>False once a hot swap or close replaced the table and context: take a new backend.</summary>
        public bool IsCurrent => epoch != 0 && VolumeSystem.Handle.IsCurrent(epoch);
        public bool IsValid => ctx != null;
    }

    /// <summary>The "volume" system library, opened through the AGES loader.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class VolumeSystem
    {
        public const string Name = "volume";
        public const string Package = "com.twest.ages.volume";

        class Key { }
        static readonly SharedStatic<ApiSlot<AgesVolumeApi>> s_Slot =
            SharedStatic<ApiSlot<AgesVolumeApi>>.GetOrCreate<Key>();
        static SystemHandle<AgesVolumeApi> s_Handle;
        static string s_Error;

        public static SystemHandle<AgesVolumeApi> Handle =>
            s_Handle ??= new SystemHandle<AgesVolumeApi>(Name, Package, AgesVolumeH.AGES_VOLUME_API_MAJOR, s_Slot);

        /// <summary>Why the library is not usable, or null.</summary>
        public static string Error => s_Error;

        public static bool TryGetBackend(out VolumeBackend backend)
        {
            backend = default;
            try
            {
                var handle = Handle;
                handle.Open();
                backend = new VolumeBackend { api = handle.Api, ctx = handle.Context, generation = handle.Generation, epoch = handle.Epoch };
                s_Error = null;
                return true;
            }
            catch (Exception e)
            {
                if (s_Error != e.Message) Debug.LogError($"[ages:volume] cannot use the volume library: {e.Message}");
                s_Error = e.Message;
                return false;
            }
        }

        // ---- cooking ----------------------------------------------------------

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

        /// <summary>
        /// Cooks a single-channel density grid (x fastest) into an "AVOL" file with the
        /// density as 8-bit UNORM in texture A, one array per animation frame.
        /// </summary>
        public static byte[] CookDensity(Vector3Int size, float voxelSizeMeters, float[][] frames, float framesPerSecond = 0f)
        {
            if (frames == null || frames.Length == 0) throw new ArgumentException("no frames", nameof(frames));
            long count = (long)size.x * size.y * size.z;
            foreach (var f in frames)
                if (f == null || f.LongLength != count) throw new ArgumentException("every frame needs size.x*y*z values");
            if (!TryGetBackend(out var b)) throw new InvalidOperationException(s_Error);

            var desc = new AgesVolumeBuilderDesc
            {
                size = (uint)sizeof(AgesVolumeBuilderDesc),
                version = AgesVolumeH.AGES_VOLUME_BUILDER_DESC_VERSION,
                frame_count = (uint)frames.Length,
                frames_per_second = framesPerSecond,
                voxel_size_m = voxelSizeMeters,
                format_a = AgesVolumeH.AGES_VOLUME_FORMAT_UNORM8,
                format_b = AgesVolumeH.AGES_VOLUME_FORMAT_NONE,
                channels_a = 1,
            };
            desc.voxels[0] = (uint)size.x;
            desc.voxels[1] = (uint)size.y;
            desc.voxels[2] = (uint)size.z;
            desc.semantic[AgesVolumeH.AGES_VOLUME_SEMANTIC_DENSITY] = 1; // texture A, channel 0
            // Centred on the object in x and z, standing on it in y.
            desc.origin_m[0] = -0.5f * size.x * voxelSizeMeters;
            desc.origin_m[2] = -0.5f * size.z * voxelSizeMeters;

            AgesVolumeBuilder builder;
            AgesCore.Check(b.api.builder_create(b.ctx, &desc, &builder), "builder_create");
            try
            {
                var box = new AgesVolumeBox();
                box.dims[0] = (uint)size.x;
                box.dims[1] = (uint)size.y;
                box.dims[2] = (uint)size.z;
                for (uint f = 0; f < frames.Length; f++)
                    fixed (float* p = frames[f])
                    {
                        var view = new AgesCview { data = p, count = (ulong)count, stride = sizeof(float) };
                        AgesCore.Check(b.api.builder_add_voxels(b.ctx, builder, f, AgesVolumeH.AGES_VOLUME_TEXTURE_A,
                            &box, &view), "builder_add_voxels");
                    }

                var stream = new MemoryStream();
                var pin = GCHandle.Alloc(stream);
                try
                {
                    var writer = new AgesWriter
                    {
                        user = (void*)GCHandle.ToIntPtr(pin),
                        write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                    };
                    int result = b.api.builder_finish(b.ctx, builder, &writer);
                    AgesHost.DrainLog();
                    AgesCore.Check(result, "builder_finish");
                    return stream.ToArray();
                }
                finally { pin.Free(); }
            }
            finally { b.api.builder_destroy(b.ctx, builder); }
        }
    }
}
