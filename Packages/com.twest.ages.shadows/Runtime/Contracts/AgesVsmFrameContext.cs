// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code). Everything a caster backend needs
// to rasterise into the physical page pool for one camera and one frame.
// Track C fills the CPU fields, the page pipeline (Track B) fills the handles in
// BeginFrame, and the caster backends (Track D) read it.
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows
{
    public sealed class AgesVsmFrameContext
    {
        public Camera Camera;
        public UniversalCameraData CameraData;
        public uint FrameNumber;

        /// <summary>This frame's raster views (CPU copy of _AgesVsmRasterViews), [0, RasterViewCount).</summary>
        public AgesVsmRasterView[] RasterViews;
        public int RasterViewCount;
        /// <summary>Shadow-map ids valid this frame are [0, ShadowMapSlots).</summary>
        public int ShadowMapSlots;
        /// <summary>Records in _AgesVsmInstances (all backends).</summary>
        public int InstanceCount;
        /// <summary>True when the pool has a separate static slice (slice 1).</summary>
        public bool StaticSeparate;
        /// <summary>True when _AgesVsmHzb holds last frame's per-page HZB.</summary>
        public bool HzbValid;

        // RenderGraph handles, imported by IAgesVsmPagePipeline.BeginFrame. Declare use with
        // builder.UseBuffer/UseTexture(handle, AccessFlags.X). Hzb is invalid when off.
        public BufferHandle Constants;
        public TextureHandle PhysicalPool;
        public TextureHandle PageTable;
        public TextureHandle PageFlags;
        public BufferHandle Projection;
        public BufferHandle RasterViewBuffer;
        public BufferHandle Instances;
        public BufferHandle DynamicPrimitives;
        public BufferHandle UncachedPageRects;
        public BufferHandle AllocatedPageRects;
        public TextureHandle Hzb;
        /// <summary>Where this frame's receivers are, for dynamic caster culling; invalid when off.</summary>
        public TextureHandle ReceiverMask;

        /// <summary>
        /// Binds every shared resource a raster kernel may read, plus the pool as UAV.
        /// Call inside a compute pass whose builder declared the matching usage.
        /// </summary>
        public void BindForRaster(ComputeCommandBuffer cmd, ComputeShader cs, int kernel)
        {
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, Constants, 0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.PhysicalPool, PhysicalPool);
            cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.PageTable, PageTable);
            cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.PageFlags, PageFlags);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.Projection, Projection);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.RasterViews, RasterViewBuffer);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.Instances, Instances);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.DynamicPrimitives, DynamicPrimitives);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.UncachedPageRects, UncachedPageRects);
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.AllocatedPageRects, AllocatedPageRects);
            if (HzbValid && Hzb.IsValid())
                cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.Hzb, Hzb);
            if (ReceiverMask.IsValid())     // read with the keyword AGES_VSM_RECEIVER_MASK
                cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.ReceiverMask, ReceiverMask);
        }
    }
}
