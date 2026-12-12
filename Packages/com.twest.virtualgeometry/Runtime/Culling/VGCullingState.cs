using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace VirtualGeometry.Culling
{
    /// <summary>Per-view Track B resources: the HZB pyramid, the private work lists and the overflow feedback.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed class VGCullingState : IDisposable
    {
        // Private words of _VGCounters (VGCull.compute).
        public const int CntBatches = 8, CntOccludedInstances = 9, CntOccludedClusters = 10, CntBatchDrops = 11,
            CntSwDemand = 12, CntHwDemand = 13, CntPressure = 14, CntOverflowFrames = 15;

        /// <summary>Hard cap on _VGBatches (16 bytes each, 1 GiB). Batches past it are skipped and reported.</summary>
        public const int MaxBatches = 1 << 26;

        public RTHandle Hzb;
        public int HzbWidth, HzbHeight, HzbMips;
        public GraphicsBuffer Batches, OccludedInstances, OccludedClusters;
        /// <summary>Batches wanted if every instance passed the instance cull (may exceed Batches.count when capped).</summary>
        public long BatchesWanted;

        /// <summary>Last read-back overflow state (one or more frames old).</summary>
        public uint LastDemand, LastCapacity, LastBatchDrops, OverflowFrames;
        /// <summary>Overflow pressure (VGCull.compute Pressure()): LOD threshold x min(p, 8), and past 8 instances
        /// under 0.5 * (p / 8 - 1) pixels are skipped.</summary>
        public float Pressure = 1f;
        public const float MaxLodBias = 8f;
        public static float SizeCullPx(float pressure) => Mathf.Max(0.5f * (pressure / MaxLodBias - 1f), 0f);

        RenderTexture m_HzbTexture;
        bool m_ReadbackPending, m_Disposed;
        static bool s_WarnedList, s_WarnedBatches;

        public void Ensure(VGViewResources view, int instanceCount, long batchCount)
        {
            int w = PreviousPowerOfTwo(view.Width / 2), h = PreviousPowerOfTwo(view.Height / 2);
            if (m_HzbTexture == null || w != HzbWidth || h != HzbHeight || !m_HzbTexture.IsCreated())
            {
                ReleaseHzb();
                HzbWidth = w; HzbHeight = h;
                HzbMips = 1 + Mathf.FloorToInt(Mathf.Log(Mathf.Max(w, h), 2f) + 0.5f);
                var desc = new RenderTextureDescriptor(w, h, RenderTextureFormat.RFloat, 0, HzbMips)
                {
                    useMipMap = true, autoGenerateMips = false, enableRandomWrite = true,
                };
                m_HzbTexture = new RenderTexture(desc) { name = "VG HZB", filterMode = FilterMode.Point };
                m_HzbTexture.Create();
                Hzb = RTHandles.Alloc(m_HzbTexture);
                view.HistoryValid = false;
            }
            BatchesWanted = batchCount;
            Grow(ref Batches, (int)Math.Min(batchCount, MaxBatches), 16, "VG Batches", MaxBatches);
            Grow(ref OccludedInstances, instanceCount, 4, "VG OccludedInstances", int.MaxValue / 4);
            Grow(ref OccludedClusters, view.MaxVisibleClusters, VGLayout.VisibleClusterStride, "VG OccludedClusters", VGConstants.MaxVisibleClustersLimit);
        }

        static int PreviousPowerOfTwo(int v) => v <= 1 ? 1 : Mathf.IsPowerOfTwo(v) ? v : Mathf.NextPowerOfTwo(v) >> 1;

        // Power-of-two growth for small lists; past 1M elements +25%, so a 5M-instance scene does not allocate 8M.
        static void Grow(ref GraphicsBuffer buffer, int count, int stride, string name, int limit)
        {
            count = Mathf.Max(1, count);
            if (buffer != null && buffer.count >= count) return;
            buffer?.Release();
            long size = count <= 1 << 20 ? Mathf.NextPowerOfTwo(count) : count + (long)count / 4;
            buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)Math.Min(size, limit), stride) { name = name };
        }

        /// <summary>
        /// Once per frame: reads back last frame's demand (asynchronously) and, while the lists are too small, asks
        /// the view for more capacity up to the budget. Past the budget the GPU raises the LOD threshold by itself.
        /// </summary>
        public void RequestFeedback(VGViewResources view, VGSettings settings, Camera camera, bool shadow)
        {
            if (m_ReadbackPending || view.Counters == null) return;
            m_ReadbackPending = true;
            int capacity = view.MaxVisibleClusters;
            AsyncGPUReadback.Request(view.Counters, r =>
            {
                m_ReadbackPending = false;
                if (r.hasError || m_Disposed) return;
                var d = r.GetData<uint>();
                Apply(view, settings, camera, shadow, capacity, d[CntSwDemand], d[CntHwDemand], d[CntOccludedClusters],
                    d[CntBatchDrops], d[CntOverflowFrames], d[CntPressure]);
            });
        }

        void Apply(VGViewResources view, VGSettings settings, Camera camera, bool shadow, int capacity, uint sw, uint hw, uint occluded,
            uint batchDrops, uint overflowFrames, uint pressureBits)
        {
            uint demand = Math.Max(Math.Max(sw, hw), occluded);
            float pressure = BitConverter.Int32BitsToSingle((int)pressureBits);
            Pressure = pressure >= 1f ? pressure : 1f;
            LastDemand = demand; LastCapacity = (uint)capacity; LastBatchDrops = batchDrops; OverflowFrames = overflowFrames;
            if (!settings.handleListOverflow) return;
            string viewName = (camera != null ? camera.name : "destroyed camera") + (shadow ? " (shadow cascade)" : "");

            int budget = Mathf.Clamp(settings.maxVisibleClustersBudget, settings.maxVisibleClusters, VGConstants.MaxVisibleClustersLimit);
            if (view.GrownVisibleClusters > budget) view.GrownVisibleClusters = budget;
            int grown = capacity;
            if (demand > 0.9 * capacity && capacity < budget)
            {
                // Room for growth: 1.5x the demand, in 64K steps, at most the budget.
                long want = ((long)(demand * 1.5) + 0xFFFF) & ~0xFFFFL;
                grown = (int)Math.Min(Math.Max(want, capacity), budget);
                view.GrownVisibleClusters = grown;
            }
            if (!s_WarnedList && (demand > capacity || Pressure > 1.001f))
            {
                s_WarnedList = true;
                Debug.LogWarning($"VirtualGeometry: the visible-cluster list of view '{viewName}' is full: {demand:N0} clusters wanted, capacity {capacity:N0}. " +
                    (grown > capacity ? $"Growing it to {grown:N0}" : $"At the budget ({budget:N0})") +
                    $"; meanwhile the LOD threshold is raised (now x{Mathf.Min(Pressure, MaxLodBias):F2}" +
                    (Pressure > MaxLodBias ? $", and instances under {SizeCullPx(Pressure):F1} px are skipped" : "") +
                    ") until the view fits. Raise VGSettings.maxVisibleClustersBudget for finer LOD at a higher cost. (Logged once.)");
            }
            if (!s_WarnedBatches && batchDrops > 0)
            {
                s_WarnedBatches = true;
                Debug.LogWarning($"VirtualGeometry: {batchDrops:N0} cluster batches of view '{viewName}' did not fit (batch list capped at {MaxBatches:N0}, {BatchesWanted:N0} wanted); some instances were skipped. (Logged once.)");
            }
        }

        void ReleaseHzb()
        {
            Hzb?.Release();
            Hzb = null;
            if (m_HzbTexture != null) CoreUtils.Destroy(m_HzbTexture);
            m_HzbTexture = null;
        }

        public void Dispose()
        {
            m_Disposed = true;
            ReleaseHzb();
            Batches?.Release(); OccludedInstances?.Release(); OccludedClusters?.Release();
            Batches = OccludedInstances = OccludedClusters = null;
        }
    }
}
