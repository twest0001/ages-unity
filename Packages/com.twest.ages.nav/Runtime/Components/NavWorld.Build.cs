// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using AOT;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>Input of one bake, in world space. Dispose after use.</summary>
    public struct NavGeometry : IDisposable
    {
        public NativeList<AgesVec3> vertices;
        public NativeList<uint> indices;
        public NativeList<AgesNavAreaVolume> volumes;

        public static NavGeometry Create(Allocator allocator) => new NavGeometry
        {
            vertices = new NativeList<AgesVec3>(1024, allocator),
            indices = new NativeList<uint>(3072, allocator),
            volumes = new NativeList<AgesNavAreaVolume>(16, allocator),
        };

        public void Dispose()
        {
            if (vertices.IsCreated) vertices.Dispose();
            if (indices.IsCreated) indices.Dispose();
            if (volumes.IsCreated) volumes.Dispose();
        }
    }

    public sealed unsafe partial class NavWorld
    {
        /// <summary>
        /// Builds every tile the box touches from `geometry` and swaps them in. Tiles
        /// build on worker threads; this call waits for them.
        /// </summary>
        public AgesNavBuildResult Build(in NavGeometry geometry, Bounds bounds)
        {
            if (!IsCreated) Create();
            System.Complete();
            var min = bounds.min.ToAges();
            var max = bounds.max.ToAges();
            uint tileCount = 0;
            var empty = new AgesView { stride = (uint)sizeof(AgesNavTileCoord) };
            int r = System.Api.tiles_in_bounds(System.Context, Handle, &min, &max, empty, &tileCount);
            if (r < 0 && tileCount == 0) Check(r, "tiles_in_bounds");
            var result = new AgesNavBuildResult
            {
                size = (uint)sizeof(AgesNavBuildResult),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
            };
            if (tileCount == 0) return result;

            using var tiles = new NativeArray<AgesNavTileCoord>((int)tileCount, Allocator.TempJob);
            Check(System.Api.tiles_in_bounds(System.Context, Handle, &min, &max, AgesCore.View(tiles), &tileCount),
                "tiles_in_bounds");

            var input = new AgesNavGeometry
            {
                size = (uint)sizeof(AgesNavGeometry),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                vertices = AgesCore.ReadView(geometry.vertices.AsArray()),
                indices = AgesCore.ReadView(geometry.indices.AsArray()),
                areas = new AgesCview { stride = sizeof(uint) },
                volumes = AgesCore.ReadView(geometry.volumes.AsArray()),
            };
            var desc = new AgesNavBuildDesc
            {
                size = (uint)sizeof(AgesNavBuildDesc),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                world = Handle,
                geometry = &input,
                tiles = AgesCore.ReadView(tiles),
            };
            AgesNavBuild build;
            uint jobs;
            Check(System.Api.build_begin(System.Context, &desc, &build, &jobs), "build_begin");

            using var error = new NativeArray<int>(1, Allocator.TempJob);
            new BuildJob { Build = build, Error = error }.Schedule((int)jobs, 1).Complete();
            // build_end must follow every build_range, whatever they returned.
            Check(System.Api.build_end(System.Context, build, &result), "build_end");
            Check(error[0], "build_range");
            return result;
        }

        [BurstCompile(CompileSynchronously = true)]
        struct BuildJob : IJobParallelFor
        {
            public AgesNavBuild Build;
            [NativeDisableParallelForRestriction] public NativeArray<int> Error;

            public void Execute(int index)
            {
                ref var slot = ref NavShared.Slot.Data;
                int r = slot.api.build_range(slot.ctx, Build, (uint)index, (uint)index + 1, 0u);
                if (r < 0) Error[0] = r;
            }
        }

        // ---- cooking -----------------------------------------------------------------

        static System.IO.MemoryStream s_Sink;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteCall(void* user, void* data, ulong size);
        static readonly WriteCall s_Write = Write;

        [MonoPInvokeCallback(typeof(WriteCall))]
        static int Write(void* user, void* data, ulong size)
        {
            if (size > int.MaxValue) return -1;
            var buffer = new byte[(int)size];
            if (size > 0) Marshal.Copy((IntPtr)data, buffer, 0, buffer.Length);
            s_Sink.Write(buffer, 0, buffer.Length);
            return 0;
        }

        /// <summary>Every tile of the world as a cooked blob (main thread).</summary>
        public byte[] Cook()
        {
            if (!IsCreated) throw new InvalidOperationException("the world is not created");
            System.Complete();
            s_Sink = new System.IO.MemoryStream();
            var writer = new AgesWriter
            {
                write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
            };
            Check(System.Api.world_cook(System.Context, Handle, &writer), "world_cook");
            var bytes = s_Sink.ToArray();
            s_Sink = null;
            return bytes;
        }
    }
}
