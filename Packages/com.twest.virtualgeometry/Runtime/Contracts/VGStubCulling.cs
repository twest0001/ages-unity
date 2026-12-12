// CONTRACT FILE (lead-owned). CPU stand-in for Track B so Track C can run alone.
// Each frame it evaluates the LOD cut on the CPU (frustum test only, no occlusion) and uploads the lists,
// counters and args with SetData. Slow, but enough for a few hundred thousand clusters.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace VirtualGeometry
{
    public enum VGStubRasterSplit { AllSoftware, AllHardware, Alternate }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class VGStubCulling : IVGCullingBackend
    {
        public static VGStubRasterSplit Split = VGStubRasterSplit.Alternate;

        readonly List<VGVisibleCluster> m_Sw = new List<VGVisibleCluster>();
        readonly List<VGVisibleCluster> m_Hw = new List<VGVisibleCluster>();
        readonly uint[] m_Counters = new uint[VGConstants.CounterWordCount];
        readonly uint[] m_Args = new uint[VGConstants.ArgsWordCount];
        readonly Plane[] m_Planes = new Plane[6];

        public bool HasPostPhase => false;

        public void RecordCull(RenderGraph rg, VGFrameContext ctx, VGPhase phase)
        {
            if (phase != VGPhase.Main) return;
            m_Sw.Clear(); m_Hw.Clear();
            GeometryUtility.CalculateFrustumPlanes(ctx.Camera, m_Planes);
            var clusters = VGScene.Clusters;
            var instances = VGScene.Instances;
            int cap = ctx.View.MaxVisibleClusters;
            for (int i = 0; i < instances.Count; i++)
            {
                var inst = instances[i];
                for (uint k = 0; k < inst.clusterCount; k++)
                {
                    uint ci = inst.firstCluster + k;
                    var c = clusters[(int)ci];
                    if (!VGLodMath.IsClusterSelected(c, inst, ctx.CameraPositionWS, ctx.NearPlane, ctx.LodScale, ctx.Settings.lodThresholdPx)) continue;
                    if (!GeometryUtility.TestPlanesAABB(m_Planes, WorldBounds(inst, c))) continue;
                    bool hw = Split == VGStubRasterSplit.AllHardware || (Split == VGStubRasterSplit.Alternate && (ci & 1) != 0);
                    var list = hw ? m_Hw : m_Sw;
                    if (list.Count < cap) list.Add(new VGVisibleCluster { instanceIndex = (uint)i, clusterIndex = ci });
                }
            }

            System.Array.Clear(m_Counters, 0, m_Counters.Length);
            m_Counters[VGConstants.CntSwTotal] = (uint)m_Sw.Count;
            m_Counters[VGConstants.CntHwTotal] = (uint)m_Hw.Count;
            m_Counters[VGConstants.CntSwRangeCount] = (uint)m_Sw.Count;
            m_Counters[VGConstants.CntHwRangeCount] = (uint)m_Hw.Count;
            System.Array.Clear(m_Args, 0, m_Args.Length);
            WriteDispatch2D(m_Args, VGConstants.ArgsSwDispatch, (uint)m_Sw.Count);
            m_Args[VGConstants.ArgsHwDraw + 0] = VGConstants.MaxClusterTriangles * 3;
            m_Args[VGConstants.ArgsHwDraw + 1] = (uint)m_Hw.Count;

            // Immediate uploads at record time: they land before this frame's GPU work executes.
            if (m_Sw.Count > 0) ctx.View.SwClusters.SetData(m_Sw);
            if (m_Hw.Count > 0) ctx.View.HwClusters.SetData(m_Hw);
            ctx.View.Counters.SetData(m_Counters);
            ctx.View.Args.SetData(m_Args);
        }

        public void RecordBuildHzb(RenderGraph rg, VGFrameContext ctx, VGPhase phase) { }
        public void Dispose() { }

        /// <summary>Dispatch args for "one group per item" with the 2D split from VGConstants.MaxDispatchX.</summary>
        public static void WriteDispatch2D(uint[] args, int wordOffset, uint count)
        {
            const uint maxX = VGConstants.MaxDispatchX;
            uint x = count < maxX ? count : maxX;
            uint y = System.Math.Min((count + maxX - 1u) / maxX, maxX);
            args[wordOffset] = x; args[wordOffset + 1] = y; args[wordOffset + 2] = count == 0 ? 0u : 1u;
        }

        static Bounds WorldBounds(in VGInstance inst, in VGCluster c)
        {
            Vector3 center = VGLodMath.TransformPoint(inst, c.boundsCenter);
            Vector3 e = c.boundsExtents;
            Vector3 r0 = inst.localToWorld0, r1 = inst.localToWorld1, r2 = inst.localToWorld2;
            var ext = new Vector3(
                Mathf.Abs(r0.x) * e.x + Mathf.Abs(r0.y) * e.y + Mathf.Abs(r0.z) * e.z,
                Mathf.Abs(r1.x) * e.x + Mathf.Abs(r1.y) * e.y + Mathf.Abs(r1.z) * e.z,
                Mathf.Abs(r2.x) * e.x + Mathf.Abs(r2.y) * e.y + Mathf.Abs(r2.z) * e.z);
            return new Bounds(center, ext * 2f);
        }
    }
}
