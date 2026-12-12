using UnityEngine;

namespace VirtualGeometry.Culling
{
    /// <summary>Test hooks for <see cref="VGGpuCulling"/>. All defaults are inert.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGCullingDebug
    {
        /// <summary>Overwrite the vis buffer before each HZB build (for use without a raster backend).</summary>
        public static bool WriteSyntheticDepth;
        /// <summary>Device depth of a wall over the left half of the screen; 0 = empty buffer.</summary>
        public static float WallDeviceDepth;
        /// <summary>Repeats every cull/HZB dispatch sequence, for timing. Results are unchanged.</summary>
        public static int RepeatCount = 1;
        /// <summary>Skip the instance-sphere pre-test (timing comparisons only). Results are unchanged.</summary>
        public static bool SkipInstanceSpheres;
        /// <summary>Shadow cascades draw one 384-vertex hardware instance per cluster instead of 32-triangle chunks
        /// (timing comparisons only).</summary>
        public static bool ShadowWholeClusters;
        /// <summary>The view most recently culled (for readback).</summary>
        public static VGViewResources LastView;
    }
}
