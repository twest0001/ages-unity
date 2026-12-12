// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapClipmap.cpp
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapCacheManager.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Prefiltered distant shadows on the pipeline side (experimental in the original
// too, off by default). The native library knows nothing of them: the projection
// records and the frame constants are completed here, after the upload is staged.
// The original also redraws the light's pages every frame and halves the widest
// pool; here cached pages are filtered again, and the feature turns itself off
// when the bordered pools would not fit a texture.
using System;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Gpu
{
    /// <summary>The textures and lists of the filtered pools.</summary>
    internal sealed class AgesVsmFilterableResources : IDisposable
    {
        public const int PageSize = 130;    // a page and its border

        public readonly uint Generation;
        public readonly RenderTexture PoolX, Merged, PrevPageTable;
        public readonly RenderTexture[] Filtered = new RenderTexture[2];    // this frame's and last frame's
        public readonly GraphicsBuffer Pages, Args, PrevIds;
        public int Current;

        public static bool Fits(in AgesVsmResourceDesc desc) =>
            desc.pool_width_pages * PageSize <= SystemInfo.maxTextureSize &&
            desc.max_physical_pages / desc.pool_width_pages * PageSize <= SystemInfo.maxTextureSize;

        public AgesVsmFilterableResources(in AgesVsmResourceDesc desc, RenderTexture pageTable)
        {
            Generation = desc.generation;
            int pagesX = (int)desc.pool_width_pages, pagesY = (int)(desc.max_physical_pages / desc.pool_width_pages);
            PoolX = Texture("AGES VSM filter rows", pagesX * 128, pagesY * 128);
            Filtered[0] = Texture("AGES VSM filtered pool 0", pagesX * PageSize, pagesY * PageSize);
            Filtered[1] = Texture("AGES VSM filtered pool 1", pagesX * PageSize, pagesY * PageSize);
            Merged = Texture("AGES VSM merged filtered pool", pagesX * PageSize, pagesY * PageSize);
            PrevPageTable = AgesVsmGpuResources.CreateTexture("AGES VSM previous page table", pageTable.width,
                                                              pageTable.height, 0, 1);
            Pages = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)desc.max_physical_pages + 1, 4);
            Args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Raw, 12, 4);
            PrevIds = new GraphicsBuffer(GraphicsBuffer.Target.Structured,
                                         (int)desc.projection_buffer_bytes / AgesVsmConstants.ProjectionRecordSize, 4);
        }

        static RenderTexture Texture(string name, int width, int height) =>
            AgesVsmGpuResources.CreateTexture(name, width, height, 0, 1, GraphicsFormat.R8_UNorm);

        public void Dispose()
        {
            foreach (RenderTexture t in new[] { PoolX, Filtered[0], Filtered[1], Merged, PrevPageTable })
            {
                t.Release();
                CoreDestroy(t);
            }
            Pages.Release();
            Args.Release();
            PrevIds.Release();
        }

        static void CoreDestroy(UnityEngine.Object o)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }
    }

    public sealed partial class AgesVsmPagePipeline
    {
        const float FilterableHistoryBlend = 0.87f;
        const int RecFilterablePoolSizeWord = 14 * 4;   // RecFilterablePhysicalPoolSize in the frame constants

        public bool PrefilteredDistant { get; set; }

        AgesVsmFilterableResources m_Filterable;
        bool m_FilterableActive;    // this frame filters
        bool m_FilterableWritten;   // the filtered pool of m_Filterable.Current holds a frame
        bool m_FilterableHistory;   // last frame's can be blended in
        bool m_FilterableRefused;
        uint[] m_FilterablePrevIds = Array.Empty<uint>();

        internal AgesVsmFilterableResources Filterable => m_Filterable;

        void ReleaseFilterable()
        {
            m_Filterable?.Dispose();
            m_Filterable = null;
            m_FilterableActive = m_FilterableWritten = false;
        }

        // After PrepareFrame has copied the upload: completes it for this feature.
        unsafe void PrepareFilterable()
        {
            bool written = m_FilterableWritten;
            m_FilterableWritten = false;
            m_FilterableActive = false;
            AgesVsmResourceDesc desc = m_Resources.Desc;
            if (!PrefilteredDistant)
            {
                ReleaseFilterable();
                return;
            }
            if (!AgesVsmFilterableResources.Fits(desc))
            {
                if (!m_FilterableRefused)
                    Debug.LogError("AGES virtual shadow maps: prefiltered distant shadows need a narrower page pool.");
                m_FilterableRefused = true;
                ReleaseFilterable();
                return;
            }
            if (m_Filterable == null || m_Filterable.Generation != desc.generation)
            {
                ReleaseFilterable();
                m_Filterable = new AgesVsmFilterableResources(desc, m_Resources.PageTable);
                written = false;
            }
            if (written) m_Filterable.Current ^= 1;
            m_FilterableActive = true;
            m_FilterableHistory = written && m_HasCacheData;

            var constants = m_Constants.Data;
            float width = desc.pool_width_pages * AgesVsmFilterableResources.PageSize;
            float height = desc.max_physical_pages / desc.pool_width_pages * AgesVsmFilterableResources.PageSize;
            constants[RecFilterablePoolSizeWord] = Bits(1f / width);
            constants[RecFilterablePoolSizeWord + 1] = Bits(1f / height);
            constants[RecFilterablePoolSizeWord + 2] = Bits(1f);
            constants[RecFilterablePoolSizeWord + 3] = Bits(1f);

            if (m_ProjectionIds.Length > 0)
            {
                byte* records = (byte*)m_Records.Data.GetUnsafePtr();
                for (int i = 0; i < m_ProjectionIds.Length; i++)
                    FlagFilterable((float*)(records + i * AgesVsmConstants.ProjectionRecordSize));
            }

            int slots = m_Filterable.PrevIds.count;
            if (m_FilterablePrevIds.Length != slots) m_FilterablePrevIds = new uint[slots];
            else Array.Clear(m_FilterablePrevIds, 0, slots);
            if (!m_FilterableHistory) return;
            for (int previous = 0; previous < m_NextData.Length; previous++)
            {
                AgesVsmNextData next = m_NextData.Data[previous];
                if ((next.flags & AgesVsmH.AGES_VSM_NEXT_ID_VALID) != 0 && next.next_id >= 0 && next.next_id < slots)
                    m_FilterablePrevIds[next.next_id] = (uint)previous + 1u;
            }
        }

        // A directional level gets the flag and, in the dynamic depth cull range, the
        // depths of the previous level's radius and its own: casters nearer the light
        // than the first are what its filtered pages record.
        static unsafe void FlagFilterable(float* record)
        {
            uint* words = (uint*)record;
            if (words[67] != 0u) return;        // not directional
            words[84] |= 1u << 7;               // AGES_VSM_PROJ_FLAG_HAS_PREFILTERED_DISTANT
            int level = (int)(words[82] >> 16) - 1024;
            int index = (int)((words[82] >> 8) & 0xFFu);
            float radius = Mathf.Pow(2f, level + 1 - record[75]);   // 75: resolution LOD bias
            float previous = index > 0 ? radius * 0.5f : 0f;
            float scale = record[10], offset = record[14];          // ShadowViewToClip z
            record[89] = -previous * scale + offset;
            record[90] = -radius * scale + offset;
        }

        static uint Bits(float v) => (uint)BitConverter.SingleToInt32Bits(v);

        // Requests of each level also go to the coarser ones, before allocation.
        void StagePropagateFilterableRequests(CommandBuffer cmd)
        {
            var r = m_Resources;
            var cs = m_Kernels.Prefiltered;
            int k = m_Kernels.PropagateRequests;
            BindConstants(cmd, cs, m_Current);
            cmd.SetComputeBufferParam(cs, k, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PageRequestFlags, r.RequestFlags[m_Current]);
            RenderTexture mask = r.ReceiverMask[m_Current];
            cmd.SetKeyword(cs, m_Kernels.PrefilteredMasks, mask != null);
            if (mask != null) cmd.SetComputeTextureParam(cs, k, AgesVsmIds.ReceiverMaskOut, mask, 0);
            DispatchPerPage(cmd, cs, k);
        }

        static readonly uint[] s_ZeroFilterArgs = new uint[12];

        // Filters this frame's depth into the pools the projection samples.
        void StagePrefilteredDistant(CommandBuffer cmd)
        {
            var r = m_Resources;
            var f = m_Filterable;
            var cs = m_Kernels.Prefiltered;
            RenderTexture filtered = f.Filtered[f.Current], history = f.Filtered[1 - f.Current];
            BindConstants(cmd, cs, m_Current);
            cmd.SetBufferData(f.Args, s_ZeroFilterArgs);
            cmd.SetBufferData(f.PrevIds, m_FilterablePrevIds);

            void Bind(int kernel)
            {
                cmd.SetComputeBufferParam(cs, kernel, AgesVsmShaderIds.Projection, r.Projection[m_Current]);
                cmd.SetComputeBufferParam(cs, kernel, AgesVsmIds.PageMetadataIn, r.PageMetadata);
                cmd.SetComputeTextureParam(cs, kernel, AgesVsmShaderIds.PageTable, r.PageTable);
            }

            int k = m_Kernels.SelectFilterable;
            Bind(k);
            cmd.SetComputeBufferParam(cs, k, AgesVsmIds.Stats, r.Stats);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmFilterablePagesOut", f.Pages);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmFilterableArgsOut", f.Args);
            cmd.DispatchCompute(cs, k, Groups(r.MaxPages, 256), 1, 1);

            k = m_Kernels.FilterableArgs;
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmFilterablePagesOut", f.Pages);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmFilterableArgsOut", f.Args);
            cmd.DispatchCompute(cs, k, 1, 1, 1);

            // byte offsets in the arguments: rows 0, pages 16, tiles 32
            void Run(int kernel, RenderTexture output, uint args)
            {
                Bind(kernel);
                cmd.SetComputeBufferParam(cs, kernel, "_AgesVsmFilterablePages", f.Pages);
                cmd.SetComputeTextureParam(cs, kernel, "_AgesVsmFilterablePoolOut", output);
                cmd.DispatchCompute(cs, kernel, f.Args, args);
            }

            cmd.SetComputeTextureParam(cs, m_Kernels.FilterX, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            Run(m_Kernels.FilterX, f.PoolX, 0);

            k = m_Kernels.FilterY;
            cmd.SetComputeTextureParam(cs, k, "_AgesVsmFilterablePoolIn", f.PoolX);
            cmd.SetComputeTextureParam(cs, k, "_AgesVsmPrevFilterablePool", history);
            cmd.SetComputeTextureParam(cs, k, "_AgesVsmPrevPageTable", f.PrevPageTable);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmPrevProjection", r.Projection[1 - m_Current]);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmFilterablePrevIds", f.PrevIds);
            cmd.SetComputeFloatParam(cs, "_AgesVsmFilterableHistoryBlend", m_FilterableHistory ? FilterableHistoryBlend : 0f);
            cmd.SetKeyword(cs, m_Kernels.PrefilteredMasks, r.ReceiverMask[m_Current] != null);
            if (r.ReceiverMask[m_Current] != null)
            {
                cmd.SetComputeTextureParam(cs, k, AgesVsmIds.PrevReceiverMask, r.ReceiverMask[1 - m_Current]);
                cmd.SetComputeIntParam(cs, AgesVsmIds.HavePrevReceiverMask, m_FilterableHistory ? 1 : 0);
            }
            Run(k, filtered, 0);

            Run(m_Kernels.FilterBorders, filtered, 16);
            cmd.SetComputeTextureParam(cs, m_Kernels.FilterMerge, "_AgesVsmFilterablePoolIn", filtered);
            Run(m_Kernels.FilterMerge, f.Merged, 32);
            Run(m_Kernels.FilterBorders, f.Merged, 16);

            cmd.CopyTexture(r.PageTable, f.PrevPageTable);
            m_FilterableWritten = true;
        }

        void BindPrefilteredProjection(CommandBuffer cmd, ComputeShader cs, int kernel)
        {
            bool sample = m_FilterableActive && m_FilterableWritten;
            cmd.SetKeyword(cs, m_Kernels.ProjectionPrefiltered, sample);
            if (sample) cmd.SetComputeTextureParam(cs, kernel, "_AgesVsmFilterablePool", m_Filterable.Merged);
        }
    }
}
