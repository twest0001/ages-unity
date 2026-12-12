// Diagnostics only: per-pass GPU times from Vulkan timestamps (Native~/vg_gputiming.cpp, Linux editor).
// Begin() on a camera, render one frame, wait for the GPU, then Collect(). Times are between consecutive marks at
// bottom-of-pipe, so they add up to the frame; passes the GPU overlaps are attributed to whichever finishes later.
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace VirtualGeometry.Diagnostics
{
    public sealed class VGGpuTimer : IDisposable
    {
        const int Slots = 256;
        const string Lib = "vggputiming";
        [DllImport(Lib)] static extern int VGTimingInit();
        [DllImport(Lib)] static extern float VGTimingPeriodNs();
        [DllImport(Lib)] static extern IntPtr VGTimingEventFunc();
        [DllImport(Lib)] static extern int VGTimingRead(ulong[] ticks, int count);

        sealed class PassData { public IntPtr Func; public int Event; }

        sealed class MarkPass : ScriptableRenderPass
        {
            public VGGpuTimer Timer;
            public string Label;
            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData) => Timer.Mark(rg, Label);
        }

        readonly Camera m_Camera;
        readonly int m_EventBase;
        readonly IntPtr m_Func;
        readonly float m_PeriodNs;
        readonly MarkPass m_Start, m_End;
        readonly List<string> m_Labels = new List<string>();
        readonly ulong[] m_Ticks = new ulong[Slots];

        public VGGpuTimer(Camera camera)
        {
            m_EventBase = VGTimingInit();
            if (m_EventBase < 0) throw new NotSupportedException("Vulkan timestamps unavailable");
            m_Func = VGTimingEventFunc();
            m_PeriodNs = VGTimingPeriodNs();
            m_Camera = camera;
            m_Start = new MarkPass { Timer = this, Label = null, renderPassEvent = RenderPassEvent.BeforeRendering };
            m_End = new MarkPass { Timer = this, Label = "URP opaques, sky and the rest", renderPassEvent = RenderPassEvent.AfterRendering };
            RenderPipelineManager.beginCameraRendering += Enqueue;
            VGPassMarks.Mark = Mark;
        }

        void Enqueue(ScriptableRenderContext context, Camera camera)
        {
            if (camera != m_Camera) return;
            m_Labels.Clear();
            var renderer = camera.GetUniversalAdditionalCameraData().scriptableRenderer;
            renderer.EnqueuePass(m_Start);
            renderer.EnqueuePass(m_End);
        }

        void Mark(RenderGraph rg, string label)
        {
            if (m_Labels.Count >= Slots) return;
            using var builder = rg.AddUnsafePass<PassData>("VG Timestamp", out var data);
            data.Func = m_Func;
            data.Event = m_EventBase + m_Labels.Count;
            m_Labels.Add(label);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext c) =>
                CommandBufferHelpers.GetNativeCommandBuffer(c.cmd).IssuePluginEvent(d.Func, d.Event));
        }

        /// <summary>Adds the last frame's times (ms) to the totals, keyed by pass label. False if the GPU results are missing.</summary>
        public bool Collect(List<string> order, Dictionary<string, double> totals)
        {
            if (m_Labels.Count < 2 || VGTimingRead(m_Ticks, m_Labels.Count) == 0) return false;
            for (int i = 1; i < m_Labels.Count; i++)
            {
                string label = m_Labels[i];
                if (!totals.ContainsKey(label)) { order.Add(label); totals[label] = 0; }
                totals[label] += (m_Ticks[i] - m_Ticks[i - 1]) * (double)m_PeriodNs * 1e-6;
            }
            return true;
        }

        public void Dispose()
        {
            RenderPipelineManager.beginCameraRendering -= Enqueue;
            VGPassMarks.Mark = null;
        }
    }
}
