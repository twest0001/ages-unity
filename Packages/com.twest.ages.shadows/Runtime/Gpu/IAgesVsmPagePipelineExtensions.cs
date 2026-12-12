// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Stages of the page pipeline that IAgesVsmPagePipeline does not
// name. A pipeline offers them by implementing this interface as well:
//
//     if (pipeline is IAgesVsmPagePipelineExtensions extra) ...
using System;
using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows.Gpu
{
    /// <summary>What a debug view shows (see Shaders/EpicDerived/DebugView.hlsl).</summary>
    public enum AgesVsmDebugView
    {
        // Per camera pixel.
        ShadowFactor = 1 << 0,
        ClipmapLevel = 1 << 1,
        VirtualPage = 1 << 2,
        CachedPage = 1 << 3,
        DirtyPage = 1 << 7,
        InvalidatedPage = 1 << 8,
        MergedPage = 1 << 9,
        /// <summary>How much of each page its receivers cover (lights with receiver masks).</summary>
        ReceiverMask = 1 << 13,
        StaticDynamic = 1 << 20,
        PageAge = 1 << 21,
        // Pictures of their own.
        ClipmapVirtualSpace = 1 << 5,
        PhysicalPool = 1 << 22,
    }

    /// <summary>A spot or point light to project (up to four per camera).</summary>
    public struct AgesVsmLocalLight
    {
        public const int MaxProjected = 4;
        public int VsmId;           // the light's first map, from get_light_bindings
        public Vector3 Position;    // world; shaders find the light's channel by it
    }

    public interface IAgesVsmPagePipelineExtensions
    {
        /// <summary>
        /// Prefiltered distant shadows of the directional light (experimental, off
        /// by default): casters far towards the light become soft filtered shadows
        /// from coarser clipmap levels. Takes effect from the next frame. Costs the
        /// filtered pools (about 4 bytes per physical texel) and the extra pages.
        /// </summary>
        bool PrefilteredDistant { get; set; }

        /// <summary>
        /// Builds this frame's per-page HZB from the occluders rasterised so
        /// far and sets ctx.HzbValid, so that backends recorded after it cull
        /// against it. Call after page setup, between the cluster casters and
        /// the other backends (it may also come before all of them: cached
        /// pages then still occlude). Does nothing when the HZB is off.
        /// </summary>
        void RecordOccluderHzb(RenderGraph rg, AgesVsmFrameContext ctx);

        /// <summary>
        /// Writes a debug view of the directional light's clipmap into output, a
        /// camera-sized colour texture with random write: colour, and in alpha how
        /// much of it covers the pixel. Call after the post raster pass.
        /// </summary>
        void RecordDebugView(RenderGraph rg, AgesVsmFrameContext ctx, int vsmId, AgesVsmDebugView view,
                             TextureHandle cameraDepth, TextureHandle output);

        /// <summary>
        /// Writes the shadow factors of the first four lights into output, one per
        /// channel (a camera-sized RGBA texture with random write), and sets the
        /// globals Shaders/AgesShadowsLocal.hlsl reads. Call after the post raster
        /// pass, every frame a camera renders: without lights it only clears the
        /// global light count (output may then be invalid).
        /// </summary>
        void RecordProjectionLocal(RenderGraph rg, AgesVsmFrameContext ctx, ReadOnlySpan<AgesVsmLocalLight> lights,
                                   TextureHandle cameraDepth, TextureHandle cameraNormals, TextureHandle output);
    }
}
