// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code). Helpers over the generated ABI
// structs (Runtime/Generated/AgesVsm.g.cs, from scripts/gen_bindings.py) that the
// GPU side uses: caster instance records and raster views.
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Shadows
{
    public static class AgesVsmConstants
    {
        public const int GpuFormat = (int)AgesVsmH.AGES_VSM_GPU_FORMAT;
        public const int PageSize = (int)AgesVsmH.AGES_VSM_PAGE_SIZE;
        public const int VirtualResolution = (int)AgesVsmH.AGES_VSM_VIRTUAL_RESOLUTION;
        public const int RasterWindowPages = (int)AgesVsmH.AGES_VSM_RASTER_WINDOW_PAGES; // 512 x 512 texels
        public const int ProjectionRecordSize = (int)AgesVsmH.AGES_VSM_PROJECTION_RECORD_SIZE;
        public const int FrameConstantWords = (int)AgesVsmH.AGES_VSM_FRAME_CONSTANT_WORDS;
        public const int InvalidationBatch = (int)AgesVsmH.AGES_VSM_INVALIDATION_BATCH;

        /// <summary>True when the GPU-record sizes match the HLSL contract (AgesVsmGpu.hlsl).</summary>
        public static bool CheckGpuRecordLayouts() =>
            UnsafeUtility.SizeOf<AgesVsmGpuInstance>() == 96 &&
            UnsafeUtility.SizeOf<AgesVsmRasterView>() == 208 &&
            UnsafeUtility.SizeOf<AgesVsmNextData>() == 16 &&
            UnsafeUtility.SizeOf<AgesVsmInvalidationItem>() == 16;
    }

    public unsafe partial struct AgesVsmGpuInstance
    {
        /// <summary>A record for one caster instance. Rows of the 3x4 affine; world space, not translated.</summary>
        public static AgesVsmGpuInstance From(in Matrix4x4 localToWorld, in Bounds localBounds, uint primitiveIndex, uint flags)
        {
            var r = new AgesVsmGpuInstance { primitive_index = primitiveIndex, flags = flags };
            for (int row = 0; row < 3; row++)
                for (int col = 0; col < 4; col++)
                    r.local_to_world[row * 4 + col] = localToWorld[row, col];
            Vector3 c = localBounds.center, e = localBounds.extents;
            r.local_bounds_center[0] = c.x; r.local_bounds_center[1] = c.y; r.local_bounds_center[2] = c.z;
            r.local_bounds_extent[0] = e.x; r.local_bounds_extent[1] = e.y; r.local_bounds_extent[2] = e.z;
            return r;
        }
    }

    public unsafe partial struct AgesVsmRasterView
    {
        public int MipLevel => (int)(mip_level_and_count & 0xFFu);
        public int MipCount => (int)(mip_level_and_count >> 8);

        /// <summary>Row <paramref name="i"/> of the translated-world-to-clip matrix.</summary>
        public Vector4 ClipRow(int i)
        {
            fixed (float* m = translated_world_to_clip)
                return new Vector4(m[i * 4], m[i * 4 + 1], m[i * 4 + 2], m[i * 4 + 3]);
        }

        /// <summary>The view's pre-view translation as one double-precision-ish vector (high + low).</summary>
        public Vector3 PreViewTranslation
        {
            get
            {
                fixed (float* h = pre_view_translation_high)
                fixed (float* l = pre_view_translation_low)
                    return new Vector3(h[0] + l[0], h[1] + l[1], h[2] + l[2]);
            }
        }
    }
}
