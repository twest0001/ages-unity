// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code). The seam between the frame driver
// and URP feature (Track C) and the GPU page pipeline (Track B).
using System;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows
{
    /// <summary>This frame's CPU output of the native library, uploaded by the page pipeline.
    /// The arrays are owned by the frame driver and valid until the frame's passes are recorded.</summary>
    public struct AgesVsmFrameUpload
    {
        public NativeArray<uint> Constants;            // AgesVsmConstants.FrameConstantWords words
        public NativeArray<uint> ProjectionIds;        // vsm ids with a new projection record this frame
        public NativeArray<byte> ProjectionRecords;    // ProjectionIds.Length * AgesVsmConstants.ProjectionRecordSize
        public NativeArray<AgesVsmNextData> NextData;  // indexed by last frame's vsm id
        public NativeArray<uint> DynamicPrimitiveBits; // by caster primitive index
        public bool PrevGpuDataValid;                  // AGES_VSM_INFO_PREV_GPU_DATA

        // The caster instances of all backends (_AgesVsmInstances).
        /// <summary>BeginFrame imports it into the context. Null: the host has set ctx.Instances itself.</summary>
        public GraphicsBuffer Instances;
        /// <summary>CPU copy of what it holds once this frame's instance upload ran, indexed like the buffer.</summary>
        public NativeArray<AgesVsmGpuInstance> InstanceRecords;
    }

    /// <summary>
    /// Track B implements this as <c>Ages.Shadows.Gpu.AgesVsmPagePipeline</c> (public
    /// parameterless ctor) in this assembly. It owns every persistent GPU resource
    /// (pool, page table, flags, metadata, page lists, HZB) and all ported kernels.
    /// Call order per camera render: EnsureResources, BeginFrame,
    /// RecordInvalidation(PRE), RecordInvalidation(POST), RecordPageSetup, the caster
    /// backends' RecordRaster, RecordPostRaster, RecordProjectionDirectional.
    /// </summary>
    public interface IAgesVsmPagePipeline : IDisposable
    {
        /// <summary>False when the GPU lacks what the kernels need (compute, R32 UAV typed loads, wave ops as required).</summary>
        bool IsSupported { get; }
        /// <summary>(Re)allocates when desc.generation changes; clears page metadata if AGES_VSM_RES_DROP_GPU_CACHE is set. Refuses (returns false) a gpu_format other than AgesVsmConstants.GpuFormat.</summary>
        bool EnsureResources(in AgesVsmResourceDesc desc);
        /// <summary>Imports resources, uploads <paramref name="upload"/> and fills the handles in <paramref name="ctx"/>.</summary>
        void BeginFrame(RenderGraph rg, AgesVsmFrameContext ctx, in AgesVsmFrameUpload upload);
        /// <summary>Phase 0 = PRE (last frame's page data, old instance records), 1 = POST (new records).</summary>
        void RecordInvalidation(RenderGraph rg, AgesVsmFrameContext ctx, int phase, NativeArray<AgesVsmInvalidationItem> items);
        /// <summary>Marks pages from the camera depth (normals optional, may be invalid), then updates,
        /// allocates and clears physical pages and builds the page table, flags and page rects.</summary>
        void RecordPageSetup(RenderGraph rg, AgesVsmFrameContext ctx, TextureHandle cameraDepth, TextureHandle cameraNormals);
        /// <summary>After all caster rasterisation: static/dynamic merge, per-page HZB, stats and feedback readback.</summary>
        void RecordPostRaster(RenderGraph rg, AgesVsmFrameContext ctx);
        /// <summary>Writes the shadow factor (1 = lit) of directional map <paramref name="vsmId"/> for every pixel into <paramref name="output"/>.</summary>
        void RecordProjectionDirectional(RenderGraph rg, AgesVsmFrameContext ctx, int vsmId, TextureHandle cameraDepth, TextureHandle cameraNormals, TextureHandle output);
        /// <summary>Latest GPU feedback whose readback completed since the last call (pass it to ages_vsm submit_feedback).</summary>
        bool TryGetFeedback(out AgesVsmGpuFeedback feedback);
    }

    public static class AgesVsmPipelines
    {
        public const string PagePipelineType = "Ages.Shadows.Gpu.AgesVsmPagePipeline";

        /// <summary>The real pipeline, or null on a branch without Track B.</summary>
        public static IAgesVsmPagePipeline CreatePagePipeline()
        {
            var t = typeof(AgesVsmPipelines).Assembly.GetType(PagePipelineType);
            return t != null ? Activator.CreateInstance(t) as IAgesVsmPagePipeline : null;
        }
    }
}
