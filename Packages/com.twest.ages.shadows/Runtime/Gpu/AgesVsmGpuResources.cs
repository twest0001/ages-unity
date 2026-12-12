// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. The persistent GPU resources of the page pipeline.
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Gpu
{
    internal sealed class AgesVsmGpuResources : IDisposable
    {
        public const int StatCount = 26;             // AGES_VSM_STAT_NUM
        public const int StatOverflowFlags = 22;     // AGES_VSM_STAT_OVERFLOW_FLAGS
        public const int FeedbackStatsOffset = 3;    // AGES_VSM_FEEDBACK_STATS_OFFSET
        public const int FeedbackWords = FeedbackStatsOffset + StatCount;
        const int PageMetadataStride = 24;

        public readonly AgesVsmResourceDesc Desc;
        public readonly int MaxPages;
        public readonly bool StaticSeparate;

        public readonly RenderTexture PhysicalPool;
        public readonly RenderTexture PageTable;
        /// <summary>Receiver masks with their mips, this frame's and last frame's; null when off.</summary>
        public readonly RenderTexture[] ReceiverMask = new RenderTexture[2];
        /// <summary>Per-page HZB (mips 0..6 of half the pool); null when occlusion is off.</summary>
        public readonly RenderTexture Hzb;
        /// <summary>Indirect arguments of the HZB passes.</summary>
        public readonly GraphicsBuffer HzbArgs;
        public const int HzbMips = 7;                // one texel per page at the top
        // [0]/[1] swap each frame: invalidation reads what the previous frame wrote.
        public readonly RenderTexture[] PageFlags = new RenderTexture[2];
        public readonly RenderTexture[] RequestFlags = new RenderTexture[2];
        public readonly GraphicsBuffer[] Constants = new GraphicsBuffer[2];
        public readonly GraphicsBuffer[] Projection = new GraphicsBuffer[2];
        public readonly GraphicsBuffer[] PageLists = new GraphicsBuffer[2];
        public readonly GraphicsBuffer[] AllocatedPageRects = new GraphicsBuffer[2];

        public readonly GraphicsBuffer ViewConstants;
        public readonly GraphicsBuffer PageMetadata;
        public readonly GraphicsBuffer UncachedPageRects;
        public readonly GraphicsBuffer DirtyPageFlags;
        public readonly GraphicsBuffer Stats;
        public readonly GraphicsBuffer Feedback;
        public readonly GraphicsBuffer SelectedPages;
        public readonly GraphicsBuffer ClearArgs;
        public readonly GraphicsBuffer MergeArgs;
        public readonly GraphicsBuffer DynamicPrimitives;

        // Sized by what a frame brings.
        public GraphicsBuffer NextData, RasterViews, ShadowMapIds, DirectionalIds, LocalIds;
        public readonly GraphicsBuffer[] InvalidationItems = new GraphicsBuffer[2];

        public AgesVsmGpuResources(in AgesVsmResourceDesc desc)
        {
            Desc = desc;
            MaxPages = (int)desc.max_physical_pages;
            int slices = Mathf.Max(1, (int)desc.pool_slices);
            StaticSeparate = slices > 1;
            int tableWidth = (int)desc.page_table_width, tableHeight = (int)desc.page_table_height;

            PhysicalPool = CreateTexture("AGES VSM physical pool", (int)desc.pool_width, (int)desc.pool_height, slices, 1);
            PageTable = CreateTexture("AGES VSM page table", tableWidth, tableHeight, 0, 1);
            int rects = (int)desc.page_rect_count;
            for (int i = 0; i < 2; i++)
            {
                PageFlags[i] = CreateTexture("AGES VSM page flags " + i, tableWidth, tableHeight, 0, (int)desc.page_table_mips);
                RequestFlags[i] = CreateTexture("AGES VSM page requests " + i, tableWidth, tableHeight, 0, 1);
                if (desc.receiver_mask_width > 0)
                    ReceiverMask[i] = CreateTexture("AGES VSM receiver masks " + i, (int)desc.receiver_mask_width,
                                                    (int)desc.receiver_mask_height, 0, (int)desc.receiver_mask_mips);
                Constants[i] = new GraphicsBuffer(GraphicsBuffer.Target.Constant, AgesVsmConstants.FrameConstantWords, 4);
                Projection[i] = new GraphicsBuffer(GraphicsBuffer.Target.Raw, (int)desc.projection_buffer_bytes / 4, 4);
                PageLists[i] = Structured((int)desc.page_list_ints, 4);
                AllocatedPageRects[i] = Structured(rects, 16);
            }
            ViewConstants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, AgesVsmViewData.RowCount, 16);
            PageMetadata = Structured(MaxPages, PageMetadataStride);
            UncachedPageRects = Structured(rects, 16);
            DirtyPageFlags = Structured((int)desc.dirty_flag_words, 4);
            Stats = Structured(StatCount, 4);
            Feedback = Structured(FeedbackWords, 4);
            // Dynamic and static slices of every page, then the tile count.
            SelectedPages = Structured(2 * MaxPages + 1, 4);
            const GraphicsBuffer.Target args = GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw;
            ClearArgs = new GraphicsBuffer(args, 4, 4);
            MergeArgs = new GraphicsBuffer(args, 4, 4);
            DynamicPrimitives = Structured((int)desc.dynamic_primitive_words, 4);
            if (desc.hzb_width > 0 && desc.hzb_mips == HzbMips)
            {
                Hzb = CreateTexture("AGES VSM HZB", (int)desc.hzb_width, (int)desc.hzb_height, Mathf.Max(1, (int)desc.hzb_slices),
                                    HzbMips, GraphicsFormat.R32_SFloat);
                HzbArgs = new GraphicsBuffer(args, 4, 4);
            }
        }

        static GraphicsBuffer Structured(int count, int stride) =>
            new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(1, count), stride);

        /// <summary>Replaces <paramref name="buffer"/> when it is too small for <paramref name="count"/> elements.</summary>
        public static void EnsureCapacity(ref GraphicsBuffer buffer, int count, int stride)
        {
            if (buffer != null && buffer.count >= count) return;
            buffer?.Release();
            buffer = Structured(Mathf.NextPowerOfTwo(Mathf.Max(64, count)), stride);
        }

        // slices == 0 makes a plain 2D texture.
        internal static RenderTexture CreateTexture(string name, int width, int height, int slices, int mips,
                                           GraphicsFormat format = GraphicsFormat.R32_UInt)
        {
            var d = new RenderTextureDescriptor(width, height)
            {
                graphicsFormat = format,
                depthStencilFormat = GraphicsFormat.None,
                dimension = slices > 0 ? TextureDimension.Tex2DArray : TextureDimension.Tex2D,
                volumeDepth = Mathf.Max(1, slices),
                msaaSamples = 1,
                useMipMap = mips > 1,
                autoGenerateMips = false,
                mipCount = mips,
                enableRandomWrite = true,
            };
            var t = new RenderTexture(d) { name = name, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp };
            if (!t.Create()) throw new InvalidOperationException("Could not create " + name + " (" + width + "x" + height + ")");
            return t;
        }

        public void Dispose()
        {
            Release(PhysicalPool);
            Release(PageTable);
            Release(Hzb);
            HzbArgs?.Release();
            for (int i = 0; i < 2; i++)
            {
                Release(PageFlags[i]);
                Release(RequestFlags[i]);
                Release(ReceiverMask[i]);
                Constants[i]?.Release();
                Projection[i]?.Release();
                PageLists[i]?.Release();
                AllocatedPageRects[i]?.Release();
                InvalidationItems[i]?.Release();
            }
            ViewConstants?.Release();
            PageMetadata?.Release();
            UncachedPageRects?.Release();
            DirtyPageFlags?.Release();
            Stats?.Release();
            Feedback?.Release();
            SelectedPages?.Release();
            ClearArgs?.Release();
            MergeArgs?.Release();
            DynamicPrimitives?.Release();
            NextData?.Release();
            RasterViews?.Release();
            ShadowMapIds?.Release();
            DirectionalIds?.Release();
            LocalIds?.Release();
        }

        static void Release(RenderTexture t)
        {
            if (t == null) return;
            t.Release();
            if (Application.isPlaying) UnityEngine.Object.Destroy(t);
            else UnityEngine.Object.DestroyImmediate(t);
        }
    }

    /// <summary>A persistent array that only grows, for staging a frame's CPU data.</summary>
    internal struct AgesVsmStaging<T> : IDisposable where T : unmanaged
    {
        NativeArray<T> m_Data;
        public int Length;

        public NativeArray<T> Data => m_Data;

        public NativeArray<T> Resize(int length)
        {
            if (!m_Data.IsCreated || m_Data.Length < length)
            {
                if (m_Data.IsCreated) m_Data.Dispose();
                m_Data = new NativeArray<T>(Mathf.NextPowerOfTwo(Mathf.Max(64, length)), Allocator.Persistent);
            }
            Length = length;
            return m_Data;
        }

        public void CopyFrom(NativeArray<T> source)
        {
            Resize(source.IsCreated ? source.Length : 0);
            if (Length > 0) NativeArray<T>.Copy(source, 0, m_Data, 0, Length);
        }

        public void Dispose()
        {
            if (m_Data.IsCreated) m_Data.Dispose();
            Length = 0;
        }
    }
}
