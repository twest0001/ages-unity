// CONTRACT FILE (lead-owned). Tunables shared by all backends (serialized on the renderer feature).
using System;
using UnityEngine;

namespace VirtualGeometry
{
    public enum VGDebugView { None, Clusters, Triangles, LodLevel, RasterPath, Depth }

    [Serializable]
    public sealed class VGSettings
    {
        [Tooltip("Max projected simplification error in pixels. 1 = visually lossless.")]
        [Min(0.05f)] public float lodThresholdPx = 1f;

        [Tooltip("Clusters whose screen rect's larger side is at most this many pixels go to the compute (SW) rasteriser; larger ones, and clusters crossing the near plane, go to the HW path.")]
        [Min(1f)] public float swMaxExtentPx = 64f;

        [Tooltip("Capacity of each visible-cluster list (SW and HW) per camera.")]
        public int maxVisibleClusters = VGConstants.DefaultMaxVisibleClusters;

        [Tooltip("When a visible-cluster list fills: grow it up to maxVisibleClustersBudget, and past that make the LOD " +
                 "coarser until the view fits, instead of dropping clusters. Off = drop what does not fit (debug).")]
        public bool handleListOverflow = true;

        [Tooltip("Largest capacity a full list may grow to, per list and camera (8 bytes per entry, 3 lists per view). " +
                 "Past it the culler raises the LOD threshold instead.")]
        public int maxVisibleClustersBudget = VGConstants.DefaultMaxVisibleClusters * 2;

        [Tooltip("Each visible instance tests only the clusters whose LOD can be selected at its distance, instead of " +
                 "every cluster of every level. Same result, much less culling work for far or dense meshes. Off = debug.")]
        public bool lodRangeCulling = true;

        [Tooltip("Shadow cascades may use a LOD whose error is up to this many shadow-map texels, where that is " +
                 "coarser than the camera's cut. URP's shadow bias is at least one texel, so half a texel does not show. " +
                 "0 = casters always use the camera's cut.")]
        [Min(0f)] public float shadowLodTexels = 0.5f;

        [Tooltip("Shadow cascades skip casters whose shadow cannot reach the camera's view: their bounds, swept away " +
                 "from the light, miss the view frustum (cut at the shadow distance and widened by the filter " +
                 "footprint). Off-screen casters inside the cascade then cost nothing. Off = debug.")]
        public bool shadowReceiverCulling = true;

        [Tooltip("Use the CPU stub culler even when the GPU culler exists (debug).")]
        public bool forceStubCulling;

        [Tooltip("Debug view that colors the output by clusters, triangles, level of detail, raster path or depth; None draws normally.")]
        public VGDebugView debugView = VGDebugView.None;
    }
}
