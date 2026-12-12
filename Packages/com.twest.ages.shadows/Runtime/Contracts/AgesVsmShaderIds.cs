// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code). Shader property names shared by all
// tracks. HLSL declarations and formats: Shaders/Contract/AgesVsmGpu.hlsl.
using UnityEngine;

namespace Ages.Shadows
{
    public static class AgesVsmShaderIds
    {
        public static readonly int Constants = Shader.PropertyToID("_AgesVsmConstants");
        public static readonly int PhysicalPool = Shader.PropertyToID("_AgesVsmPhysicalPool");
        public static readonly int PageTable = Shader.PropertyToID("_AgesVsmPageTable");
        public static readonly int PageFlags = Shader.PropertyToID("_AgesVsmPageFlags");
        public static readonly int PageRequestFlags = Shader.PropertyToID("_AgesVsmPageRequestFlags");
        public static readonly int Projection = Shader.PropertyToID("_AgesVsmProjection");
        public static readonly int NextData = Shader.PropertyToID("_AgesVsmNextData");
        public static readonly int RasterViews = Shader.PropertyToID("_AgesVsmRasterViews");
        public static readonly int Instances = Shader.PropertyToID("_AgesVsmInstances");
        public static readonly int InvalidationItems = Shader.PropertyToID("_AgesVsmInvalidationItems");
        public static readonly int DynamicPrimitives = Shader.PropertyToID("_AgesVsmDynamicPrimitives");
        public static readonly int UncachedPageRects = Shader.PropertyToID("_AgesVsmUncachedPageRects");
        public static readonly int AllocatedPageRects = Shader.PropertyToID("_AgesVsmAllocatedPageRects");
        public static readonly int Hzb = Shader.PropertyToID("_AgesVsmHzb");
        public static readonly int ReceiverMask = Shader.PropertyToID("_AgesVsmReceiverMask");
        public static readonly int ScreenShadow = Shader.PropertyToID("_AgesVsmScreenShadow");

        /// <summary>Per-dispatch: x = raster view index, y = first instance, z = instance count, w = flags.</summary>
        public static readonly int DrawParams = Shader.PropertyToID("_AgesVsmDrawParams");
    }
}
