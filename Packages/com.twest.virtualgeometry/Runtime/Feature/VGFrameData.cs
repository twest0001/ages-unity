// Per-camera frame data for passes that run after VG rasterisation, such as a screen-space shadow projection.
using UnityEngine.Rendering;

namespace VirtualGeometry
{
    /// <summary>
    /// Present in a camera's frameData from the VG raster pass on. Context gives this frame's vis buffer
    /// (Context.VisBuffer, readable with VGVisBuffer.hlsl; depth in the high word), view-projection and size.
    /// Declare the buffer with builder.UseBuffer before reading it.
    /// </summary>
    public sealed class VGFrameData : ContextItem
    {
        public VGFrameContext Context;
        /// <summary>True when this camera's VG surfaces went into the GBuffer (deferred); the colour resolve then skips.</summary>
        public bool ResolvedToGBuffer;
        public override void Reset() { Context = null; ResolvedToGBuffer = false; }
    }
}
