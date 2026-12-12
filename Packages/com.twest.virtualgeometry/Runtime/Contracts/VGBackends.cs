// CONTRACT FILE (lead-owned). The seam between Track B (culling) and Track C (raster/resolve).
using System;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;

namespace VirtualGeometry
{
    /// <summary>
    /// Track B implements this as <c>VirtualGeometry.Culling.VGGpuCulling</c> (public parameterless ctor).
    /// Post-conditions of RecordCull(phase): _VGSwClusters/_VGHwClusters hold this phase's visible clusters at slots
    /// [CntSwRangeBase, +CntSwRangeCount) / [CntHwRangeBase, +CntHwRangeCount); _VGArgs SW dispatch and HW draw args
    /// describe exactly those ranges; totals never exceed View.MaxVisibleClusters (overflow is dropped, not wrapped).
    /// RecordCull(Main) also resets the counters at the start of the frame.
    /// </summary>
    public interface IVGCullingBackend : IDisposable
    {
        /// <summary>False = only the Main phase is run (no occlusion re-test).</summary>
        bool HasPostPhase { get; }
        void RecordCull(RenderGraph rg, VGFrameContext ctx, VGPhase phase);
        /// <summary>Called after the raster of <paramref name="phase"/>; builds the HZB from _VGVisBuffer depth.</summary>
        void RecordBuildHzb(RenderGraph rg, VGFrameContext ctx, VGPhase phase);
    }

    /// <summary>Track C implements this as <c>VirtualGeometry.Raster.VGGpuRaster</c> (public parameterless ctor).</summary>
    public interface IVGRasterBackend : IDisposable
    {
        /// <summary>False when the GPU lacks 64-bit buffer atomics (ComputeShader.IsSupported on the SW kernel). The feature then disables VG.</summary>
        bool IsSupported { get; }
        /// <summary>Clears _VGVisBuffer to 0.</summary>
        void RecordClear(RenderGraph rg, VGFrameContext ctx);
        /// <summary>Rasterises the current phase's SW and HW ranges into _VGVisBuffer.</summary>
        void RecordRaster(RenderGraph rg, VGFrameContext ctx, VGPhase phase);
        /// <summary>Shades covered pixels into URP's active colour and writes their depth into URP's active depth.</summary>
        void RecordResolve(RenderGraph rg, VGFrameContext ctx, ContextContainer frameData);
    }

    /// <summary>Finds the real backends by name so each track's branch builds and runs without the other.</summary>
    public static class VGBackends
    {
        public const string GpuCullingType = "VirtualGeometry.Culling.VGGpuCulling";
        public const string GpuRasterType = "VirtualGeometry.Raster.VGGpuRaster";

        public static IVGCullingBackend CreateCulling(bool forceStub) =>
            (!forceStub ? Create<IVGCullingBackend>(GpuCullingType) : null) ?? new VGStubCulling();

        public static IVGRasterBackend CreateRaster() =>
            Create<IVGRasterBackend>(GpuRasterType) ?? new VGNullRaster();

        static T Create<T>(string typeName) where T : class
        {
            var t = typeof(VGBackends).Assembly.GetType(typeName);
            return t != null ? Activator.CreateInstance(t) as T : null;
        }
    }

    /// <summary>Raster stand-in for Track B's branch: does nothing. Track B fills _VGVisBuffer with its own synthetic depth for HZB tests.</summary>
    public sealed class VGNullRaster : IVGRasterBackend
    {
        public bool IsSupported => true;
        public void RecordClear(RenderGraph rg, VGFrameContext ctx) { }
        public void RecordRaster(RenderGraph rg, VGFrameContext ctx, VGPhase phase) { }
        public void RecordResolve(RenderGraph rg, VGFrameContext ctx, ContextContainer frameData) { }
        public void Dispose() { }
    }
}
