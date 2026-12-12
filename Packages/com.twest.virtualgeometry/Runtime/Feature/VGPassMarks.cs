// Diagnostics hook for GPU timing: called while the render graph is recorded, after each virtual-geometry step.
// The name says what was recorded since the previous mark. Null (and free) in normal use.
using System;
using UnityEngine.Rendering.RenderGraphModule;

namespace VirtualGeometry
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGPassMarks
    {
        public static Action<RenderGraph, string> Mark;
    }
}
