// CONTRACT FILE (lead-owned). Per-camera GPU resources that persist across frames.
using System;
using UnityEngine;

namespace VirtualGeometry
{
    public sealed class VGViewResources : IDisposable
    {
        public int Width { get; private set; }
        public int Height { get; private set; }
        public int MaxVisibleClusters { get; private set; }

        public GraphicsBuffer VisBuffer { get; private set; }   // Raw, Width*Height*2 uints (8 bytes / pixel)
        public GraphicsBuffer SwClusters { get; private set; }  // Structured VGVisibleCluster
        public GraphicsBuffer HwClusters { get; private set; }  // Structured VGVisibleCluster
        public GraphicsBuffer Counters { get; private set; }    // Raw, VGConstants.CounterWordCount uints
        public GraphicsBuffer Args { get; private set; }        // IndirectArguments | Raw, VGConstants.ArgsWordCount uints

        public Matrix4x4 PrevViewProj = Matrix4x4.identity;
        /// <summary>False on the first frame, after a resize, or after a camera cut. Track B sets it true after its HZB is built.</summary>
        public bool HistoryValid;
        public int FrameIndex;
        /// <summary>Capacity the culler asked for after the lists overflowed (0 = none). Ensure never allocates less.</summary>
        public int GrownVisibleClusters;

        /// <summary>Per-view state owned by Track B (HZB pyramid, private lists). Disposed with the view.</summary>
        public IDisposable CullingState;
        /// <summary>Per-view state owned by Track C.</summary>
        public IDisposable RasterState;

        /// <summary>(Re)allocates when size or capacity change. Returns true if anything was reallocated. A new size or new
        /// counters invalidate history; new list capacity does not.</summary>
        public bool Ensure(int width, int height, int maxVisibleClusters)
        {
            maxVisibleClusters = Mathf.Clamp(Mathf.Max(maxVisibleClusters, GrownVisibleClusters), 1024, VGConstants.MaxVisibleClustersLimit);
            bool changed = false, history = false;
            if (VisBuffer == null || width != Width || height != Height)
            {
                VisBuffer?.Release();
                VisBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Raw, Mathf.Max(1, width * height) * 2, 4) { name = "VG VisBuffer" };
                Width = width; Height = height; changed = history = true;
            }
            if (SwClusters == null || maxVisibleClusters != MaxVisibleClusters)
            {
                SwClusters?.Release(); HwClusters?.Release();
                SwClusters = new GraphicsBuffer(GraphicsBuffer.Target.Structured, maxVisibleClusters, VGLayout.VisibleClusterStride) { name = "VG SwClusters" };
                HwClusters = new GraphicsBuffer(GraphicsBuffer.Target.Structured, maxVisibleClusters, VGLayout.VisibleClusterStride) { name = "VG HwClusters" };
                MaxVisibleClusters = maxVisibleClusters; changed = true;
            }
            if (Counters == null)
            {
                Counters = new GraphicsBuffer(GraphicsBuffer.Target.Raw, VGConstants.CounterWordCount, 4) { name = "VG Counters" };
                Args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw, VGConstants.ArgsWordCount, 4) { name = "VG Args" };
                Counters.SetData(new uint[VGConstants.CounterWordCount]);
                Args.SetData(new uint[VGConstants.ArgsWordCount]);
                changed = history = true;
            }
            // The cluster lists are per-frame scratch: resizing them keeps last frame's HZB valid.
            if (history) HistoryValid = false;
            return changed;
        }

        public void Dispose()
        {
            VisBuffer?.Release(); SwClusters?.Release(); HwClusters?.Release(); Counters?.Release(); Args?.Release();
            VisBuffer = SwClusters = HwClusters = Counters = Args = null;
            CullingState?.Dispose(); CullingState = null;
            RasterState?.Dispose(); RasterState = null;
        }
    }
}
