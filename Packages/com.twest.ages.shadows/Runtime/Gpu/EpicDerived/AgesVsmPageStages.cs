// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapProjection.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The GPU work of one frame as command-buffer stages: the pass order, dispatch
// setup and tuning defaults of the original, over Unity command buffers.
// AgesVsmPagePipeline.cs wraps each stage in a RenderGraph pass.
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Shadows.Gpu
{
    public sealed partial class AgesVsmPagePipeline
    {
        const int MaxGroups = 65535;
        const int ClipLevelDimPages = 128;

        const int BinCount = 4;

        // Byte offsets in a projection record.
        const int RecordLightType = 268, RecordPackedLevel = 328, RecordFlags = 336, RecordMinMip = 348, RecordLightId = 352;
        const uint ProjectionFlagUnreferenced = 1u << 2;

        // Tuning, defaults as in the source engine.
        const int MaxPageAgeSinceLastRequest = 1000;
        const int DeferredInvalidationBudget = -1;      // unbounded

        static readonly uint[] s_ZeroArgs = { 0u, 0u, 1u, 0u };

        static int Groups(int count, int size) => (count + size - 1) / size;

        // Per-page dispatch bins, and the lights the marking kernel walks.
        unsafe void BuildMapLists()
        {
            int count = m_ProjectionIds.Length;
            var r = m_Resources;
            byte* records = (byte*)(count > 0 ? m_Records.Data.GetUnsafePtr() : null);
            NativeArray<uint> ids = m_ProjectionIds.Data;

            m_BinnedIds.Resize(count);
            m_DirectionalIds.Resize(count);
            m_LocalIds.Resize(count);
            NativeArray<uint> binned = m_BinnedIds.Data, directional = m_DirectionalIds.Data, local = m_LocalIds.Data;
            int numDirectional = 0, numLocal = 0;
            Array.Clear(m_BinSizes, 0, BinCount);

            var bins = new NativeArray<byte>(count, Allocator.Temp);
            var localFirst = new System.Collections.Generic.SortedDictionary<uint, uint>();
            for (int i = 0; i < count; i++)
            {
                byte* record = records + (long)i * AgesVsmConstants.ProjectionRecordSize;
                uint id = ids[i];
                bool single = id < AgesVsmH.AGES_VSM_MAX_SINGLE_PAGE_MAPS;
                uint minMip = *(uint*)(record + RecordMinMip);
                int bin = single ? 3 : minMip < 6 ? (int)minMip / 2 : 3;
                bins[i] = (byte)bin;
                m_BinSizes[bin]++;

                uint lightType = *(uint*)(record + RecordLightType);
                uint flags = *(uint*)(record + RecordFlags);
                if ((flags & ProjectionFlagUnreferenced) != 0) continue;
                if (lightType == 0u)
                {
                    uint packed = *(uint*)(record + RecordPackedLevel);
                    if (packed != 0xFFFFFFFFu && ((packed >> 8) & 0xFFu) == 0u) directional[numDirectional++] = id;
                }
                else if (!single)
                {
                    // The first map of a light (a point light's six faces follow it).
                    uint light = *(uint*)(record + RecordLightId);
                    if (!localFirst.TryGetValue(light, out uint first) || id < first) localFirst[light] = id;
                }
            }
            foreach (var pair in localFirst) local[numLocal++] = pair.Value;

            var next = new NativeArray<int>(BinCount, Allocator.Temp);
            for (int b = 1; b < BinCount; b++) next[b] = next[b - 1] + m_BinSizes[b - 1];
            for (int i = 0; i < count; i++)
            {
                int b = bins[i];
                binned[next[b]] = ids[i];
                next[b] = next[b] + 1;
            }
            next.Dispose();
            bins.Dispose();

            m_DirectionalIds.Length = numDirectional;
            m_LocalIds.Length = numLocal;
            AgesVsmGpuResources.EnsureCapacity(ref r.ShadowMapIds, count, 4);
            AgesVsmGpuResources.EnsureCapacity(ref r.DirectionalIds, numDirectional, 4);
            AgesVsmGpuResources.EnsureCapacity(ref r.LocalIds, numLocal, 4);
        }

        // ---- frame upload ---------------------------------------------------
        internal void StageUpload(CommandBuffer cmd)
        {
            var r = m_Resources;
            int cur = m_Current;
            cmd.SetBufferData(r.Constants[cur], m_Constants.Data, 0, 0, m_Constants.Length);

            // Records are indexed by id; upload runs of consecutive ids at once.
            const int words = AgesVsmConstants.ProjectionRecordSize / 4;
            for (int i = 0; i < m_ProjectionIds.Length;)
            {
                int run = 1;
                while (i + run < m_ProjectionIds.Length && m_ProjectionIds.Data[i + run] == m_ProjectionIds.Data[i] + run) run++;
                cmd.SetBufferData(r.Projection[cur], m_Records.Data, i * words, (int)m_ProjectionIds.Data[i] * words, run * words);
                i += run;
            }

            if (m_NextData.Length > 0) cmd.SetBufferData(r.NextData, m_NextData.Data, 0, 0, m_NextData.Length);
            if (m_RasterViewCount > 0) cmd.SetBufferData(r.RasterViews, m_RasterViews.Data, 0, 0, m_RasterViewCount);
            if (m_DynamicBits.Length > 0) cmd.SetBufferData(r.DynamicPrimitives, m_DynamicBits.Data, 0, 0, m_DynamicBits.Length);
            if (m_BinnedIds.Length > 0) cmd.SetBufferData(r.ShadowMapIds, m_BinnedIds.Data, 0, 0, m_BinnedIds.Length);
            if (m_DirectionalIds.Length > 0) cmd.SetBufferData(r.DirectionalIds, m_DirectionalIds.Data, 0, 0, m_DirectionalIds.Length);
            if (m_LocalIds.Length > 0) cmd.SetBufferData(r.LocalIds, m_LocalIds.Data, 0, 0, m_LocalIds.Length);

            if (m_ClearMetadata)
            {
                var u = m_Kernels.Utility;
                cmd.SetComputeIntParam(u, AgesVsmIds.ClearCount, r.MaxPages);
                cmd.SetComputeBufferParam(u, m_Kernels.ClearMetadata, AgesVsmIds.PageMetadata, r.PageMetadata);
                cmd.DispatchCompute(u, m_Kernels.ClearMetadata, Groups(r.MaxPages, 64), 1, 1);
                m_ClearMetadata = false;
            }
            ClearUints(cmd, r.DirtyPageFlags, (int)r.Desc.dirty_flag_words);
            ClearUints(cmd, r.Stats, AgesVsmGpuResources.StatCount);
        }

        void ClearUints(CommandBuffer cmd, GraphicsBuffer buffer, int count)
        {
            var u = m_Kernels.Utility;
            cmd.SetComputeIntParam(u, AgesVsmIds.ClearCount, count);
            cmd.SetComputeBufferParam(u, m_Kernels.ClearUints, AgesVsmIds.ClearBuffer, buffer);
            cmd.DispatchCompute(u, m_Kernels.ClearUints, Groups(count, 64), 1, 1);
        }

        void ClearTexture(CommandBuffer cmd, RenderTexture texture)
        {
            var u = m_Kernels.Utility;
            int width = texture.width, height = texture.height;
            for (int mip = 0; mip < texture.mipmapCount; mip++)
            {
                int w = Mathf.Max(1, width >> mip), h = Mathf.Max(1, height >> mip);
                cmd.SetComputeIntParams(u, AgesVsmIds.ClearSize, w, h);
                cmd.SetComputeTextureParam(u, m_Kernels.ClearTexture, AgesVsmIds.ClearTexture, texture, mip);
                cmd.DispatchCompute(u, m_Kernels.ClearTexture, Groups(w, 8), Groups(h, 8), 1);
            }
        }

        // ---- binding helpers --------------------------------------------------
        void BindConstants(CommandBuffer cmd, ComputeShader cs, int index) =>
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, m_Resources.Constants[index], 0,
                                              AgesVsmConstants.FrameConstantWords * 4);

        void BindViewConstants(CommandBuffer cmd, ComputeShader cs) =>
            cmd.SetComputeConstantBufferParam(cs, AgesVsmIds.ViewConstants, m_Resources.ViewConstants, 0,
                                              AgesVsmViewData.RowCount * 16);

        // Dispatch over every page of every map, in bins of similar page counts.
        void DispatchPerPage(CommandBuffer cmd, ComputeShader cs, int kernel)
        {
            cmd.SetComputeBufferParam(cs, kernel, AgesVsmIds.ShadowMapIds, m_Resources.ShadowMapIds);
            int offset = 0;
            for (int bin = 0; bin < BinCount; bin++)
            {
                int n = m_BinSizes[bin];
                if (n == 0) continue;
                cmd.SetComputeIntParam(cs, AgesVsmIds.ShadowMapIdsOffset, offset);
                cmd.SetComputeIntParam(cs, AgesVsmIds.NumShadowMapIds, n);
                if (bin < BinCount - 1)
                {
                    int dim = bin == 0 ? 8 : bin == 1 ? 4 : 1;
                    cmd.SetComputeIntParam(cs, AgesVsmIds.PerPageDispatchDim, dim * 8);
                    cmd.SetComputeIntParam(cs, AgesVsmIds.UseThreadPerId, 0);
                    cmd.DispatchCompute(cs, kernel, dim, dim, n);
                }
                else
                {
                    int groups = Groups(n, 64);
                    cmd.SetComputeIntParam(cs, AgesVsmIds.PerPageDispatchDim, groups * 8);
                    cmd.SetComputeIntParam(cs, AgesVsmIds.UseThreadPerId, 1);
                    cmd.DispatchCompute(cs, kernel, groups, 1, 1);
                }
                offset += n;
            }
        }

        // ---- invalidation (against the previous frame's data) ---------------
        internal void StageInvalidate(CommandBuffer cmd, int phase, GraphicsBuffer instances)
        {
            var r = m_Resources;
            int count = m_Items[phase].Length;
            cmd.SetBufferData(r.InvalidationItems[phase], m_Items[phase].Data, 0, 0, count);

            var cs = m_Kernels.Invalidation;
            int k = m_Kernels.Invalidate;
            int prev = 1 - m_Current;
            BindConstants(cmd, cs, prev);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[prev]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageFlags, r.PageFlags[prev]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageRequestFlags, r.RequestFlags[prev]);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.AllocatedPageRects, r.AllocatedPageRects[prev]);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Instances, instances);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.InvalidationItems, r.InvalidationItems[phase]);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.DynamicPrimitives, r.DynamicPrimitives);
            cmd.SetComputeIntParam(cs, AgesVsmIds.DynamicPrimitiveWords, m_DynamicBits.Length);
            for (int offset = 0; offset < count; offset += MaxGroups)
            {
                cmd.SetComputeIntParam(cs, AgesVsmIds.InvalidationItemOffset, offset);
                cmd.DispatchCompute(cs, k, Mathf.Min(count - offset, MaxGroups), 1, 1);
            }
        }

        // ---- page setup -------------------------------------------------------
        internal void StagePageSetup(CommandBuffer cmd, RenderTargetIdentifier depth, RenderTargetIdentifier normals, bool hasNormals)
        {
            StageClearPageData(cmd);
            StageMarkPages(cmd, depth, normals, hasNormals);
            if (m_FilterableActive) StagePropagateFilterableRequests(cmd);
            StageResolveRequests(cmd);
        }

        internal void StageClearPageData(CommandBuffer cmd)
        {
            var r = m_Resources;
            cmd.SetBufferData(r.ViewConstants, m_ViewRows.Data, 0, 0, AgesVsmViewData.RowCount);
            ClearTexture(cmd, r.PageTable);
            ClearTexture(cmd, r.PageFlags[m_Current]);
            ClearTexture(cmd, r.RequestFlags[m_Current]);
            if (r.ReceiverMask[m_Current] != null) ClearTexture(cmd, r.ReceiverMask[m_Current]);
        }

        /// <summary>From the request flags to mapped, cleared pages.</summary>
        internal void StageResolveRequests(CommandBuffer cmd)
        {
            StageAllocatePages(cmd);
            StageBuildPageTable(cmd);
            StageInitializePages(cmd);
            StageFeedbackStatus(cmd);
        }

        internal void StageMarkPages(CommandBuffer cmd, RenderTargetIdentifier depth, RenderTargetIdentifier normals, bool hasNormals)
        {
            var r = m_Resources;
            var cs = m_Kernels.Marking;
            cmd.SetKeyword(cs, m_Kernels.MarkingNormals, hasNormals);
            BindConstants(cmd, cs, m_Current);
            BindViewConstants(cmd, cs);
            RenderTexture mask = r.ReceiverMask[m_Current];
            cmd.SetKeyword(cs, m_Kernels.MarkingMasks, mask != null);
            if (mask != null)
            {
                cmd.SetComputeTextureParam(cs, m_Kernels.MarkCoarse, AgesVsmIds.ReceiverMaskOut, mask, 0);
                cmd.SetComputeTextureParam(cs, m_Kernels.MarkPixels, AgesVsmIds.ReceiverMaskOut, mask, 0);
            }

            // Coarse pages first: pixel marking then adds the detail geometry flag.
            int k = m_Kernels.MarkCoarse;
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageRequestFlags, r.RequestFlags[m_Current]);
            if (m_MapCount > 0) cmd.DispatchCompute(cs, k, Groups(m_MapCount, 256), 1, 1);

            k = m_Kernels.MarkPixels;
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageRequestFlags, r.RequestFlags[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneDepth, depth);
            if (hasNormals) cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneNormals, normals);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.DirectionalLightIds, r.DirectionalIds);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.LocalLightIds, r.LocalIds);
            int stride = m_ViewSettings.MarkingStride;
            cmd.DispatchCompute(cs, k, Groups(Groups(m_ViewWidth, stride), 8), Groups(Groups(m_ViewHeight, stride), 8), 1);
        }

        void BindPhysical(CommandBuffer cmd, int k)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.Stats, r.Stats);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PageMetadata, r.PageMetadata);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PhysicalPageLists, r.PageLists[m_Current]);
        }

        // Cache update and allocation, from the request flags.
        internal void StageAllocatePages(CommandBuffer cmd)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            int cur = m_Current, prev = 1 - m_Current;
            int pageGroups = Groups(r.MaxPages, 256);

            cmd.SetKeyword(cs, m_Kernels.PhysicalCache, m_HasCacheData);
            cmd.SetKeyword(cs, m_Kernels.PhysicalWaves, m_Kernels.UseWaves);
            BindConstants(cmd, cs, cur);

            int k = m_Kernels.InitRects;
            int rectsToClear = m_MapCount * 8;
            BindPhysical(cmd, k);
            cmd.SetComputeIntParam(cs, AgesVsmIds.NumPageRectsToClear, rectsToClear);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.UncachedPageRectsOut, r.UncachedPageRects);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.AllocatedPageRectsOut, r.AllocatedPageRects[cur]);
            // At least one group: it also resets the list counters.
            cmd.DispatchCompute(cs, k, Mathf.Max(1, Groups(rectsToClear, 256)), 1, 1);

            k = m_Kernels.UpdateAddresses;
            BindPhysical(cmd, k);
            cmd.SetComputeIntParam(cs, AgesVsmIds.NextDataCount, m_NextData.Length);
            if (m_HasCacheData)
            {
                cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.NextData, r.NextData);
                cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PrevPageRequestFlags, r.RequestFlags[prev]);
            }
            cmd.DispatchCompute(cs, k, pageGroups, 1, 1);

            k = m_Kernels.UpdatePages;
            BindPhysical(cmd, k);
            if (m_HasCacheData)
                cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PrevPhysicalPageLists, r.PageLists[prev]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageRequestFlagsIn, r.RequestFlags[cur]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsOut, r.PageFlags[cur], 0);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageTableOut, r.PageTable);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.DirtyPageFlags, r.DirtyPageFlags);
            cmd.SetComputeIntParam(cs, AgesVsmIds.DynamicPageInvalidation, 1);
            cmd.SetComputeIntParam(cs, AgesVsmIds.AllocateViaLru, 1);
            cmd.SetComputeIntParam(cs, AgesVsmIds.MaxPageAge, MaxPageAgeSinceLastRequest);
            cmd.SetComputeIntParam(cs, AgesVsmIds.DeferredBudget, DeferredInvalidationBudget);
            cmd.DispatchCompute(cs, k, pageGroups, 1, 1);

            k = m_Kernels.PackAvailable;
            BindPhysical(cmd, k);
            cmd.DispatchCompute(cs, k, 1, 1, 1);

            StageAppendLists(cmd, emptyToAvailable: true);

            k = m_Kernels.Allocate;
            BindPhysical(cmd, k);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageRequestFlagsIn, r.RequestFlags[cur]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsOut, r.PageFlags[cur], 0);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageTableOut, r.PageTable);
            DispatchPerPage(cmd, cs, k);
        }

        void StageAppendLists(CommandBuffer cmd, bool emptyToAvailable)
        {
            var cs = m_Kernels.Physical;
            int k = m_Kernels.AppendLists;
            BindPhysical(cmd, k);
            cmd.SetComputeIntParam(cs, AgesVsmIds.AppendEmptyToAvailable, emptyToAvailable ? 1 : 0);
            cmd.SetComputeIntParam(cs, AgesVsmIds.UpdateCounts, 0);
            cmd.DispatchCompute(cs, k, Groups(m_Resources.MaxPages, 256), 1, 1);
            cmd.SetComputeIntParam(cs, AgesVsmIds.UpdateCounts, 1);
            cmd.DispatchCompute(cs, k, 1, 1, 1);
        }

        // Hierarchical flags, page rects and coarse fallbacks in the page table.
        internal void StageBuildPageTable(CommandBuffer cmd)
        {
            var r = m_Resources;
            var cs = m_Kernels.Table;
            int cur = m_Current;
            int pageGroups = Groups(r.MaxPages, 256);
            BindConstants(cmd, cs, cur);

            int k = m_Kernels.Hierarchical;
            var flags = r.PageFlags[cur];
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PageMetadataIn, r.PageMetadata);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsOut, flags, 0);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip1, flags, 1);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip2, flags, 2);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip3, flags, 3);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip4, flags, 4);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip5, flags, 5);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsMip6, flags, 6);
            cmd.DispatchCompute(cs, k, pageGroups, 1, 1);

            RenderTexture mask = r.ReceiverMask[cur];
            if (mask != null)
            {
                k = m_Kernels.HierarchicalMasks;
                cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[cur]);
                cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PageMetadataIn, r.PageMetadata);
                cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageFlags, flags);
                for (int mip = 0; mip < AgesVsmIds.ReceiverMaskMips.Length; mip++)
                    cmd.SetComputeTextureParam(cs, k, AgesVsmIds.ReceiverMaskMips[mip], mask, mip);
                cmd.DispatchCompute(cs, k, pageGroups, 1, 1);
            }

            k = m_Kernels.RectBounds;
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PageMetadataIn, r.PageMetadata);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageFlagsOut, flags, 0);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.UncachedPageRectsOut, r.UncachedPageRects);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.AllocatedPageRectsOut, r.AllocatedPageRects[cur]);
            cmd.DispatchCompute(cs, k, pageGroups, 1, 1);

            k = m_Kernels.Propagate;
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[cur]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PageTableOut, r.PageTable);
            DispatchPerPage(cmd, cs, k);
        }

        // Clears (or copies cached static depth into) the pages about to be rendered.
        internal void StageInitializePages(CommandBuffer cmd)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            BindConstants(cmd, cs, m_Current);

            cmd.SetBufferData(r.ClearArgs, s_ZeroArgs);
            int k = m_Kernels.SelectInitialize;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.IndirectArgsOut, r.ClearArgs);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.SelectedPagesOut, r.SelectedPages);
            cmd.SetComputeIntParam(cs, AgesVsmIds.UseClearedFlags, 1);
            cmd.DispatchCompute(cs, k, Groups(r.MaxPages, 256), 1, 1);

            FinalizeArgs(cmd, r.ClearArgs);
            DispatchSelected(cmd, m_Kernels.Initialize, r.ClearArgs);
        }

        void FinalizeArgs(CommandBuffer cmd, GraphicsBuffer args)
        {
            var r = m_Resources;
            var u = m_Kernels.Utility;
            int k = m_Kernels.FinalizeArgs;
            cmd.SetComputeBufferParam(u, k, AgesVsmIds.IndirectArgsOut, args);
            cmd.SetComputeBufferParam(u, k, AgesVsmIds.SelectedPagesOut, r.SelectedPages);
            cmd.SetComputeIntParam(u, AgesVsmIds.SelectedTileCountOffset, 2 * r.MaxPages);
            cmd.DispatchCompute(u, k, 1, 1, 1);
        }

        void DispatchSelected(CommandBuffer cmd, int k, GraphicsBuffer args)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.SelectedPages, r.SelectedPages);
            cmd.SetComputeIntParam(cs, AgesVsmIds.SelectedTileCountOffset, 2 * r.MaxPages);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.DispatchCompute(cs, k, args, 0u);
        }

        // Free page count for the feedback, then the unused pages go to the end of
        // the requested list, which is next frame's least-recently-used order.
        void StageFeedbackStatus(CommandBuffer cmd)
        {
            var cs = m_Kernels.Physical;
            int k = m_Kernels.FeedbackStatus;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.Feedback, m_Resources.Feedback);
            cmd.DispatchCompute(cs, k, 1, 1, 1);
            StageAppendLists(cmd, emptyToAvailable: false);
        }

        // ---- after rasterisation ----------------------------------------------
        internal void StagePostRaster(CommandBuffer cmd)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            var u = m_Kernels.Utility;
            int cur = m_Current;
            int pageGroups = Groups(r.MaxPages, 256);

            BindConstants(cmd, u, cur);
            int k = m_Kernels.MarkDirty;
            cmd.SetComputeBufferParam(u, k, AgesVsmIds.PageMetadataIn, r.PageMetadata);
            cmd.SetComputeTextureParam(u, k, AgesVsmShaderIds.PageFlags, r.PageFlags[cur]);
            cmd.SetComputeBufferParam(u, k, AgesVsmIds.DirtyPageFlags, r.DirtyPageFlags);
            cmd.DispatchCompute(u, k, Groups(r.MaxPages, 64), 1, 1);

            cmd.SetKeyword(cs, m_Kernels.PhysicalWaves, m_Kernels.UseWaves);
            BindConstants(cmd, cs, cur);
            k = m_Kernels.UpdateDirty;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.DirtyPageFlags, r.DirtyPageFlags);
            cmd.DispatchCompute(cs, k, pageGroups, 1, 1);

            if (r.StaticSeparate)
            {
                cmd.SetBufferData(r.MergeArgs, s_ZeroArgs);
                k = m_Kernels.SelectMerge;
                BindPhysical(cmd, k);
                cmd.SetComputeBufferParam(cs, k, AgesVsmIds.IndirectArgsOut, r.MergeArgs);
                cmd.SetComputeBufferParam(cs, k, AgesVsmIds.SelectedPagesOut, r.SelectedPages);
                cmd.DispatchCompute(cs, k, pageGroups, 1, 1);
                FinalizeArgs(cmd, r.MergeArgs);
                DispatchSelected(cmd, m_Kernels.Merge, r.MergeArgs);
            }

            if (r.Hzb != null) StageHzb(cmd, countStats: true);
            if (m_FilterableActive) StagePrefilteredDistant(cmd);

            k = m_Kernels.CopyStats;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.Feedback, r.Feedback);
            cmd.DispatchCompute(cs, k, 1, 1, 1);
            cmd.RequestAsyncReadback(r.Feedback, m_OnFeedback);
        }

        // The per-page HZB of every page whose source slice changed this frame
        // (VirtualShadowMapArray::UpdateHZB). Runs before the occludees' raster
        // and again after all raster.
        internal void StageHzb(CommandBuffer cmd, bool countStats)
        {
            var r = m_Resources;
            var cs = m_Kernels.Physical;
            int cur = m_Current;
            cmd.SetKeyword(cs, m_Kernels.PhysicalWaves, m_Kernels.UseWaves);
            BindConstants(cmd, cs, cur);

            cmd.SetBufferData(r.HzbArgs, s_ZeroArgs);
            int k = m_Kernels.SelectHzb;
            BindPhysical(cmd, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.IndirectArgsOut, r.HzbArgs);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.SelectedPagesOut, r.SelectedPages);
            cmd.SetComputeIntParam(cs, AgesVsmIds.HzbCountStats, countStats ? 1 : 0);
            cmd.DispatchCompute(cs, k, Groups(r.MaxPages, 256), 1, 1);
            FinalizeArgs(cmd, r.HzbArgs);

            k = m_Kernels.BuildHzb;
            for (int mip = 0; mip < 5; mip++)
                cmd.SetComputeTextureParam(cs, k, AgesVsmIds.HzbOut[mip], r.Hzb, mip);
            DispatchSelected(cmd, k, r.HzbArgs);

            // Mips 5 and 6 from mip 4.
            k = m_Kernels.BuildHzbTop;
            for (int i = 0; i < 3; i++)
                cmd.SetComputeTextureParam(cs, k, AgesVsmIds.HzbOut[i], r.Hzb, 4 + i);
            DispatchSelected(cmd, k, r.HzbArgs);
        }

        // ---- projection -------------------------------------------------------
        internal void StageProjectDirectional(CommandBuffer cmd, int vsmId, RenderTargetIdentifier depth,
                                              RenderTargetIdentifier normals, bool hasNormals, RenderTargetIdentifier output)
        {
            var r = m_Resources;
            var cs = m_Kernels.Projection;
            int k = m_Kernels.Project;
            cmd.SetKeyword(cs, m_Kernels.ProjectionNormals, hasNormals);
            cmd.SetKeyword(cs, m_Kernels.ProjectionWaves, m_Kernels.UseWaves);
            BindConstants(cmd, cs, m_Current);
            BindViewConstants(cmd, cs);
            BindPrefilteredProjection(cmd, cs, k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageTable, r.PageTable);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneDepth, depth);
            if (hasNormals) cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneNormals, normals);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.ScreenShadow, output);
            cmd.SetComputeIntParam(cs, AgesVsmIds.ProjectionVsmId, vsmId);
            cmd.DispatchCompute(cs, k, Groups(m_ViewWidth, 8), Groups(m_ViewHeight, 8), 1);
            BindLookupGlobals(cmd, vsmId);
        }

        // ---- debug views ------------------------------------------------------
        internal void StageDebugView(CommandBuffer cmd, int vsmId, AgesVsmDebugView view,
                                     RenderTargetIdentifier depth, RenderTargetIdentifier output)
        {
            var r = m_Resources;
            var cs = m_Kernels.Debug;
            int k = view == AgesVsmDebugView.ClipmapVirtualSpace ? m_Kernels.DebugClipmap
                  : view == AgesVsmDebugView.PhysicalPool ? m_Kernels.DebugPool
                  : m_Kernels.DebugScreen;
            BindConstants(cmd, cs, m_Current);
            BindViewConstants(cmd, cs);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageTable, r.PageTable);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.PageMetadataIn, r.PageMetadata);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.AllocatedPageRects, r.AllocatedPageRects[m_Current]);
            RenderTexture mask = r.ReceiverMask[m_Current];
            cmd.SetKeyword(cs, m_Kernels.DebugMasks, mask != null);
            if (mask != null && k == m_Kernels.DebugScreen) cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.ReceiverMask, mask);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneDepth, depth);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.DebugOutput, output);
            cmd.SetComputeIntParam(cs, AgesVsmIds.ProjectionVsmId, vsmId);
            cmd.SetComputeIntParam(cs, AgesVsmIds.DebugMode, (int)view);
            cmd.SetComputeIntParams(cs, AgesVsmIds.DebugSize, m_ViewWidth, m_ViewHeight, 8, 0);
            cmd.DispatchCompute(cs, k, Groups(m_ViewWidth, 8), Groups(m_ViewHeight, 8), 1);
        }

        // ---- local lights ------------------------------------------------------
        readonly int[] m_LocalProjectIds = new int[AgesVsmLocalLight.MaxProjected];
        readonly Vector4[] m_LocalProjectPositions = new Vector4[AgesVsmLocalLight.MaxProjected];
        int m_LocalProjectCount;

        internal void PrepareLocalLights(System.ReadOnlySpan<AgesVsmLocalLight> lights)
        {
            m_LocalProjectCount = Mathf.Min(lights.Length, AgesVsmLocalLight.MaxProjected);
            for (int i = 0; i < AgesVsmLocalLight.MaxProjected; i++)
            {
                bool used = i < m_LocalProjectCount;
                m_LocalProjectIds[i] = used ? lights[i].VsmId : 0;
                m_LocalProjectPositions[i] = used
                    ? new Vector4(lights[i].Position.x, lights[i].Position.y, lights[i].Position.z, 1f)
                    : Vector4.zero;
            }
        }

        internal void StageProjectLocal(CommandBuffer cmd, RenderTargetIdentifier depth, RenderTargetIdentifier normals,
                                        bool hasNormals, RenderTargetIdentifier output)
        {
            cmd.SetGlobalInt(AgesVsmIds.LocalLightCount, m_LocalProjectCount);
            cmd.SetGlobalVectorArray(AgesVsmIds.LocalLightPositions, m_LocalProjectPositions);
            if (m_LocalProjectCount == 0) return;

            var r = m_Resources;
            var cs = m_Kernels.Projection;
            int k = m_Kernels.ProjectLocal;
            cmd.SetKeyword(cs, m_Kernels.ProjectionNormals, hasNormals);
            cmd.SetKeyword(cs, m_Kernels.ProjectionWaves, m_Kernels.UseWaves);
            BindConstants(cmd, cs, m_Current);
            BindViewConstants(cmd, cs);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageTable, r.PageTable);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneDepth, depth);
            if (hasNormals) cmd.SetComputeTextureParam(cs, k, AgesVsmIds.SceneNormals, normals);
            cmd.SetComputeTextureParam(cs, k, AgesVsmIds.LocalShadow, output);
            cmd.SetComputeIntParams(cs, AgesVsmIds.LocalVsmIds, m_LocalProjectIds);
            cmd.SetComputeIntParam(cs, AgesVsmIds.LocalCount, m_LocalProjectCount);
            cmd.DispatchCompute(cs, k, Groups(m_ViewWidth, 8), Groups(m_ViewHeight, 8), 1);
        }

        // What AgesVsmSampleDirectional(positionWS) in custom shaders reads.
        void BindLookupGlobals(CommandBuffer cmd, int vsmId)
        {
            var r = m_Resources;
            cmd.SetGlobalConstantBuffer(r.Constants[m_Current], AgesVsmShaderIds.Constants, 0,
                                        AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetGlobalConstantBuffer(r.ViewConstants, AgesVsmIds.ViewConstants, 0, AgesVsmViewData.RowCount * 16);
            cmd.SetGlobalBuffer(AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetGlobalTexture(AgesVsmShaderIds.PageTable, r.PageTable);
            cmd.SetGlobalTexture(AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.SetGlobalInt(AgesVsmIds.ProjectionVsmId, vsmId);
        }

        void OnFeedback(AsyncGPUReadbackRequest request)
        {
            if (request.hasError) return;
            NativeArray<uint> words = request.GetData<uint>();
            if (words.Length < AgesVsmGpuResources.FeedbackWords) return;
            m_Feedback = DecodeFeedback(words);
            m_HasFeedback = true;
        }

        internal static unsafe AgesVsmGpuFeedback DecodeFeedback(NativeArray<uint> words)
        {
            var f = new AgesVsmGpuFeedback
            {
                size = (uint)sizeof(AgesVsmGpuFeedback),
                version = AgesVsmH.AGES_VSM_GPU_FEEDBACK_VERSION,
                frame_number = words[0],
                free_physical_pages = (int)words[1],
                global_resolution_lod_bias = System.BitConverter.Int32BitsToSingle((int)words[2]),
                stat_count = AgesVsmGpuResources.StatCount,
            };
            for (int i = 0; i < AgesVsmGpuResources.StatCount; i++)
                f.stats[i] = words[AgesVsmGpuResources.FeedbackStatsOffset + i];
            f.overflow_flags = words[AgesVsmGpuResources.FeedbackStatsOffset + AgesVsmGpuResources.StatOverflowFlags];
            if (f.free_physical_pages < 0) f.overflow_flags |= AgesVsmH.AGES_VSM_OVERFLOW_PAGE_POOL;
            return f;
        }
    }
}
