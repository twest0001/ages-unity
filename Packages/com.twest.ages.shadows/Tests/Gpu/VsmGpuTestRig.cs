// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Builds the inputs the native library would build (resource
// description, frame constants, projection records) and drives the pipeline's
// stages without a render pipeline.
using System;
using System.Collections.Generic;
using Ages.Shadows.Gpu;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Gpu
{
    /// <summary>The frame constants, written with the native writer's cbuffer packing.</summary>
    sealed class ConstantsBlob
    {
        public readonly uint[] Words = new uint[AgesVsmConstants.FrameConstantWords];
        public readonly List<(string name, int word, int count)> Fields = new List<(string, int, int)>();
        int m_At;

        void Push(string name, params uint[] v)
        {
            Fields.Add((name, m_At, v.Length));
            foreach (uint x in v) Words[m_At++] = x;
        }

        static uint F(float v) => (uint)BitConverter.SingleToInt32Bits(v);

        public void U(string name, uint v) => Push(name, v);
        public void I(string name, int v) => Push(name, (uint)v);
        public void Float(string name, float v) => Push(name, F(v));
        public void Int2(string name, int x, int y)
        {
            if ((m_At & 3) == 3) m_At++;
            Push(name, (uint)x, (uint)y);
        }
        public void Float4(string name, float x, float y, float z, float w)
        {
            m_At = (m_At + 3) & ~3;
            Push(name, F(x), F(y), F(z), F(w));
        }
    }

    struct ClipLevel
    {
        public int Level;               // absolute clipmap level
        public float Radius, HalfDepth; // world half extents of the level's square and depth range
        public bool Coarse;
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed class VsmRig : IDisposable
    {
        public const int EntriesPerRow = 8;
        public const uint RequestFlags = 1u | 8u | 16u;     // allocated, detail geometry, primary request
        public const uint CoarseFlags = 1u | 16u;

        public readonly AgesVsmPagePipeline Pipeline = new AgesVsmPagePipeline();
        public readonly AgesVsmResourceDesc Desc;
        public readonly ClipLevel[] Levels;
        public readonly AgesVsmFrameContext Context = new AgesVsmFrameContext();
        public readonly Camera Camera;
        public readonly int Width, Height;
        public int RaysDirectional = 4, SamplesPerRay = 8;
        public float ScreenRayLength = 0.015f;
        public readonly Texture2D Depth;
        public readonly ComputeShader Tests;
        public Vector3 LightDirection = Vector3.up;         // towards the light
        uint m_Frame;
        static uint s_Generation;

        public const int FirstId = (int)AgesVsmH.AGES_VSM_MAX_SINGLE_PAGE_MAPS;     // first full map

        public VsmRig(int poolPagesX, int poolPagesY, int levelCount, int width = 128, int height = 128,
                      int firstLevel = 4, int coarseFromIndex = int.MaxValue, bool hzb = false,
                      bool receiverMasks = false)
        {
            Width = width;
            Height = height;
            Levels = new ClipLevel[levelCount];
            for (int i = 0; i < levelCount; i++)
                Levels[i] = new ClipLevel
                {
                    Level = firstLevel + i,
                    Radius = Mathf.Pow(2f, firstLevel + i + 1),
                    HalfDepth = 8f * Mathf.Pow(2f, i),
                    Coarse = i >= coarseFromIndex,
                };

            Desc = MakeDesc(poolPagesX, poolPagesY, levelCount, ++s_Generation);
            if (hzb)
            {
                AgesVsmResourceDesc desc = Desc;
                desc.hzb_width = desc.pool_width / 2;
                desc.hzb_height = desc.pool_height / 2;
                desc.hzb_mips = AgesVsmGpuResources.HzbMips;
                desc.hzb_slices = 1;
                Desc = desc;
            }
            if (receiverMasks)
            {
                AgesVsmResourceDesc desc = Desc;
                desc.receiver_mask_width = 2 * desc.page_table_width;
                desc.receiver_mask_height = 2 * desc.page_table_height;
                desc.receiver_mask_mips = 8;
                Desc = desc;
            }
            if (!Pipeline.EnsureResources(Desc)) throw new InvalidOperationException("EnsureResources failed");

            var go = new GameObject("vsm test camera") { hideFlags = HideFlags.HideAndDontSave };
            Camera = go.AddComponent<Camera>();
            Camera.enabled = false;
            Camera.fieldOfView = 36f;
            Camera.aspect = (float)width / height;
            Camera.nearClipPlane = 0.1f;
            Camera.farClipPlane = 1000f;
            LookDownFrom(new Vector3(0f, 3f, 0f));
            Context.Camera = Camera;

            Depth = new Texture2D(width, height, TextureFormat.RFloat, false, true) { filterMode = FilterMode.Point };
            Tests = AssetDatabase.LoadAssetAtPath<ComputeShader>(
                "Packages/com.twest.ages.shadows/Shaders/Tests/AgesVsmTestKernels.compute");
            if (Tests == null) throw new InvalidOperationException("test kernels missing");
        }

        public static AgesVsmResourceDesc MakeDesc(int pagesX, int pagesY, int fullMaps, uint generation)
        {
            uint pages = (uint)(pagesX * pagesY);
            uint rows = (uint)((fullMaps + 1 + EntriesPerRow - 1) / EntriesPerRow);
            uint slots = AgesVsmH.AGES_VSM_MAX_SINGLE_PAGE_MAPS + rows * EntriesPerRow;
            return new AgesVsmResourceDesc
            {
                version = AgesVsmH.AGES_VSM_RESOURCE_DESC_VERSION,
                gpu_format = AgesVsmH.AGES_VSM_GPU_FORMAT,
                generation = generation,
                max_physical_pages = pages,
                pool_width = (uint)pagesX * 128u,
                pool_height = (uint)pagesY * 128u,
                pool_width_pages = (uint)pagesX,
                pool_slices = 2,
                page_table_width = EntriesPerRow * 128u,
                page_table_height = rows * 192u,
                page_table_mips = 7,
                projection_buffer_bytes = slots * (uint)AgesVsmConstants.ProjectionRecordSize,
                page_list_ints = 4u * (pages + 1u),
                page_rect_count = (uint)Mathf.NextPowerOfTwo((int)(slots * 8u)),
                dirty_flag_words = pages * 6u + 1u,
                dynamic_primitive_words = 2,
            };
        }

        public void LookDownFrom(Vector3 position)
        {
            Camera.transform.SetPositionAndRotation(position, Quaternion.Euler(90f, 0f, 0f));
        }

        public AgesVsmViewData View => AgesVsmViewData.From(Context, Width, Height);

        /// <summary>A depth texture showing the plane y = 0 (or sky), seen from straight above.</summary>
        public float FillDepthPlane(bool sky = false)
        {
            float d = 0f;
            if (!sky)
            {
                Vector4 clip = View.GpuProjection * new Vector4(0f, 0f, -Camera.transform.position.y, 1f);
                d = clip.z / clip.w;
            }
            var data = new float[Width * Height];
            for (int i = 0; i < data.Length; i++) data[i] = d;
            Depth.SetPixelData(data, 0);
            Depth.Apply(false);
            return d;
        }

        public ConstantsBlob MakeConstants(uint frame)
        {
            var d = Desc;
            int pagesX = (int)d.pool_width_pages, pagesY = (int)(d.max_physical_pages / d.pool_width_pages);
            float tw = d.page_table_width, th = d.page_table_height;
            var w = new ConstantsBlob();
            w.U("NumFullShadowMaps", (uint)Levels.Length);
            w.U("NumSinglePageShadowMaps", 0);
            w.U("MaxPhysicalPages", d.max_physical_pages);
            w.U("NumShadowMapSlots", (uint)(FirstId + Levels.Length));
            w.U("StaticCachedArrayIndex", d.pool_slices > 1 ? 1u : 0u);
            w.U("StaticHZBArrayIndex", 0);
            w.U("PhysicalPageRowMask", (uint)pagesX - 1u);
            w.U("PhysicalPageRowShift", (uint)Mathf.RoundToInt(Mathf.Log(pagesX, 2f)));
            w.U("PackedShadowMaskMaxLightCount", 16);
            w.Float4("RecPhysicalPoolSize", 1f / pagesX, 1f / pagesY, 1f, 1f);
            w.Int2("PhysicalPoolSize", (int)d.pool_width, (int)d.pool_height);
            w.Int2("PhysicalPoolSizePages", pagesX, pagesY);
            w.U("PageTableRowShift", 3);
            w.U("PageTableRowMask", EntriesPerRow - 1);
            w.Float4("PageTableTextureSizeInvSize", tw, th, 1f / tw, 1f / th);
            w.Float4("PageReceiverMaskTextureSizeInvSize", 1f, 1f, 1f, 1f);
            w.U("bExcludeNonClusteredFromCoarsePages", 0);
            w.Float("CoarsePagePixelThresholdDynamic", 0f);
            w.Float("CoarsePagePixelThresholdStatic", 0f);
            w.Float("CoarsePagePixelThresholdDynamicCluster", 0f);
            w.U("SceneFrameNumber", frame);
            w.Float("GlobalResolutionLodBias", 0f);
            w.I("MipModeLocal", 0);
            w.Float("ScreenRayLength", ScreenRayLength);
            w.Float("NormalBias", 0.5f);          // as the native side writes it
            w.U("SMRTAdaptiveRayCount", 1);
            w.I("SMRTRayCountLocal", 7);
            w.I("SMRTSamplesPerRayLocal", 8);
            w.Float("SMRTExtrapolateMaxSlopeLocal", 0.05f);
            w.Float("SMRTTexelDitherScaleLocal", 2f);
            w.Float("SMRTMaxSlopeBiasLocal", 50f);
            w.Float("SMRTCotMaxRayAngleFromLight", 20f);
            w.I("SMRTRayCountDirectional", RaysDirectional);
            w.I("SMRTSamplesPerRayDirectional", SamplesPerRay);
            w.Float("SMRTExtrapolateMaxSlopeDirectional", 5f);
            w.Float("SMRTTexelDitherScaleDirectional", 2f);
            w.Float("SMRTRayLengthScaleDirectional", 1.5f);
            w.U("SMRTHairRayCount", 1);
            w.Float4("RecFilterablePhysicalPoolSize", 0f, 0f, 1f, 1f);
            w.U("MaxLightGridEntryIndex", 0);
            w.U("DirectionalLightIdCount", 1);
            return w;
        }

        // ---- projection records ------------------------------------------------
        // Level i: u = x / 2R + .5, v = z / 2R + .5, depth = y / 2D + .5 (light from +Y),
        // shadow translated world = world.
        public Matrix4x4 WorldToShadowUv(int level)
        {
            ClipLevel l = Levels[level];
            Matrix4x4 m = Matrix4x4.zero;
            m.m00 = 0.5f / l.Radius; m.m03 = 0.5f;
            m.m12 = 0.5f / l.Radius; m.m13 = 0.5f;
            m.m21 = 0.5f / l.HalfDepth; m.m23 = 0.5f;
            m.m33 = 1f;
            return m;
        }

        // Row-vector matrices stored row by row: row i is column i of the column form.
        static void PutColumns(float[] r, int at, Matrix4x4 m)
        {
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++)
                    r[at + i * 4 + j] = m[j, i];
        }

        static float Bits(uint v) => BitConverter.Int32BitsToSingle((int)v);

        float[] MakeRecord(int index)
        {
            ClipLevel l = Levels[index];
            var r = new float[AgesVsmConstants.ProjectionRecordSize / 4];
            Matrix4x4 uv = WorldToShadowUv(index);

            Matrix4x4 viewToClip = Matrix4x4.identity;
            viewToClip.m00 = 1f / l.Radius;
            viewToClip.m11 = 1f / l.Radius;
            viewToClip.m22 = -0.5f / l.HalfDepth;     // view z points away from the light
            viewToClip.m23 = 0.5f;      // row 3, column 2 in row-vector form
            PutColumns(r, 0, viewToClip);
            PutColumns(r, 16, uv);
            PutColumns(r, 32, uv.inverse);
            // Planes transform by the inverse: row i of the row-vector form is row i of it.
            Matrix4x4 inverse = uv.inverse;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++)
                    r[48 + i * 4 + j] = inverse[i, j];

            r[64] = LightDirection.x; r[65] = LightDirection.y; r[66] = LightDirection.z;
            r[67] = Bits(0);                                        // directional
            r[79] = Mathf.Sin(0.5f * Mathf.Deg2Rad);
            r[80] = Bits(2); r[81] = Bits(2);                       // corner offset of a centred level
            int remaining = Levels.Length - index;
            r[82] = Bits(((uint)(l.Level + 1024) << 16) | ((uint)index << 8) | (uint)remaining);
            r[84] = Bits((l.Coarse ? 1u << 3 : 0u) | (Desc.receiver_mask_width > 0 ? 1u << 5 : 0u));
            r[86] = 1f;                                             // texel dither scale
            r[88] = Bits(0);                                        // light id
            r[90] = float.MaxValue;
            return r;
        }

        // ---- frames --------------------------------------------------------------
        public NativeArray<AgesVsmNextData> NextData(int offsetX, int offsetY)
        {
            var next = new NativeArray<AgesVsmNextData>(FirstId + Levels.Length, Allocator.Temp);
            for (int i = 0; i < Levels.Length; i++)
            {
                int id = FirstId + i;
                next[id] = new AgesVsmNextData
                {
                    flags = AgesVsmH.AGES_VSM_NEXT_KEEP_PAGE | AgesVsmH.AGES_VSM_NEXT_ID_VALID,
                    next_id = id,
                    page_offset_x = offsetX,
                    page_offset_y = offsetY,
                };
            }
            return next;
        }

        public void FillRecords(NativeArray<uint> ids, NativeArray<byte> records)
        {
            int words = AgesVsmConstants.ProjectionRecordSize / 4;
            NativeArray<float> floats = records.Reinterpret<float>(1);
            for (int i = 0; i < Levels.Length; i++)
            {
                ids[i] = (uint)(FirstId + i);
                NativeArray<float>.Copy(MakeRecord(i), 0, floats, i * words, words);
            }
        }

        /// <summary>The CPU side of a frame plus the upload stage.</summary>
        public CommandBuffer BeginFrame(bool prevValid, int offsetX = 0, int offsetY = 0)
        {
            uint frame = ++m_Frame;
            Context.FrameNumber = frame;
            int n = Levels.Length;
            var constants = new NativeArray<uint>(MakeConstants(frame).Words, Allocator.Temp);
            var ids = new NativeArray<uint>(n, Allocator.Temp);
            var records = new NativeArray<byte>(n * AgesVsmConstants.ProjectionRecordSize, Allocator.Temp);
            FillRecords(ids, records);
            var bits = new NativeArray<uint>(new[] { 1u, 0u }, Allocator.Temp);   // primitive 0 moves
            var upload = new AgesVsmFrameUpload
            {
                Constants = constants,
                ProjectionIds = ids,
                ProjectionRecords = records,
                NextData = prevValid ? NextData(offsetX, offsetY) : default,
                DynamicPrimitiveBits = bits,
                PrevGpuDataValid = prevValid,
            };
            Pipeline.PrepareFrame(Context, upload);
            Pipeline.PrepareView(View, hasNormals: false);
            var cmd = new CommandBuffer { name = "vsm test" };
            Pipeline.StageUpload(cmd);
            return cmd;
        }

        /// <summary>Submits the frame and counts its pages as built.</summary>
        public void EndFrame(CommandBuffer cmd)
        {
            Pipeline.MarkSetupRecorded();
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();
            AsyncGPUReadback.WaitAllRequests();
        }

        /// <summary>Texel of a level's page table that holds page (0, 0) of mip 0.</summary>
        public static Vector2Int TableOrigin(int level)
        {
            int entry = level + 1;      // entry 0 is for the single-page maps
            return new Vector2Int(entry % EntriesPerRow * 128, entry / EntriesPerRow * 192);
        }

        /// <summary>Stands in for marking: requests exactly these pages.</summary>
        public void RequestPages(CommandBuffer cmd, ICollection<Vector3Int> pages, uint flags = RequestFlags)
        {
            var entries = new uint[Mathf.Max(1, pages.Count) * 4];
            int i = 0;
            foreach (Vector3Int p in pages)     // x, y = page, z = level
            {
                Vector2Int o = TableOrigin(p.z);
                entries[i++] = (uint)(o.x + p.x);
                entries[i++] = (uint)(o.y + p.y);
                entries[i++] = flags;
                entries[i++] = 0;
            }
            int k = Tests.FindKernel("AgesVsmTestRequestPages");
            var buffer = Temp(entries.Length / 4, 16);
            buffer.SetData(entries);
            cmd.SetComputeBufferParam(Tests, k, "_AgesVsmTestPages", buffer);
            cmd.SetComputeIntParam(Tests, "_AgesVsmTestPageCount", pages.Count);
            cmd.SetComputeTextureParam(Tests, k, AgesVsmShaderIds.PageRequestFlags,
                                       Pipeline.Resources.RequestFlags[Pipeline.CurrentIndex]);
            cmd.DispatchCompute(Tests, k, (pages.Count + 63) / 64, 1, 1);
        }

        /// <summary>
        /// Stands in for the casters: writes depth into the listed level-0 pages of the
        /// first map, for virtual u below stepU.
        /// </summary>
        public void WriteStep(CommandBuffer cmd, IReadOnlyList<Vector3Int> pages, float stepU, float depth, int slice)
        {
            var entries = new uint[pages.Count * 4];
            for (int i = 0; i < pages.Count; i++)
            {
                entries[i * 4] = (uint)FirstId;
                entries[i * 4 + 1] = (uint)pages[i].x;
                entries[i * 4 + 2] = (uint)pages[i].y;
            }
            var buffer = Temp(pages.Count, 16);
            buffer.SetData(entries);
            int k = Tests.FindKernel("AgesVsmTestWriteStep");
            var r = Pipeline.Resources;
            cmd.SetComputeConstantBufferParam(Tests, AgesVsmShaderIds.Constants, r.Constants[Pipeline.CurrentIndex],
                                              0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetComputeBufferParam(Tests, k, "_AgesVsmTestPages", buffer);
            cmd.SetComputeIntParam(Tests, "_AgesVsmTestPageCount", pages.Count);
            cmd.SetComputeFloatParam(Tests, "_AgesVsmTestStepU", stepU);
            cmd.SetComputeFloatParam(Tests, "_AgesVsmTestStepDepth", depth);
            cmd.SetComputeIntParam(Tests, "_AgesVsmTestSlice", slice);
            cmd.SetComputeTextureParam(Tests, k, AgesVsmShaderIds.PageTable, r.PageTable);
            cmd.SetComputeTextureParam(Tests, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.DispatchCompute(Tests, k, 16, 16, pages.Count);
        }

        /// <summary>A frame whose requests are given instead of marked.</summary>
        public void Frame(ICollection<Vector3Int> pages, bool prevValid, int offsetX = 0, int offsetY = 0,
                          Action<CommandBuffer> beforeSetup = null)
        {
            CommandBuffer cmd = BeginFrame(prevValid, offsetX, offsetY);
            beforeSetup?.Invoke(cmd);
            Pipeline.StageClearPageData(cmd);
            RequestPages(cmd, pages);
            Pipeline.StageResolveRequests(cmd);
            Pipeline.StagePostRaster(cmd);
            EndFrame(cmd);
        }

        readonly List<IDisposable> m_Temporaries = new List<IDisposable>();

        public GraphicsBuffer Temp(int count, int stride)
        {
            var b = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(1, count), stride);
            m_Temporaries.Add(b);
            return b;
        }

        // ---- readbacks -----------------------------------------------------------
        public static uint[] Read(GraphicsBuffer buffer, int count)
        {
            var data = new uint[count];
            buffer.GetData(data, 0, 0, count);
            return data;
        }

        public static uint[] Read(RenderTexture texture, int mip = 0)
        {
            AsyncGPUReadbackRequest request = AsyncGPUReadback.Request(texture, mip);
            request.WaitForCompletion();
            if (request.hasError) throw new InvalidOperationException("readback of " + texture.name + " failed");
            return request.GetData<uint>().ToArray();
        }

        public uint[] PageTable() => Read(Pipeline.Resources.PageTable);
        public uint[] PageFlags() => Read(Pipeline.Resources.PageFlags[Pipeline.CurrentIndex]);
        public uint[] Stats() => Read(Pipeline.Resources.Stats, AgesVsmGpuResources.StatCount);
        public int FreePages() => (int)Read(Pipeline.Resources.Feedback, 2)[1];

        public int TexelIndex(Vector3Int page)
        {
            Vector2Int o = TableOrigin(page.z);
            return (o.y + page.y) * (int)Desc.page_table_width + o.x + page.x;
        }

        public void Dispose()
        {
            Pipeline.Dispose();
            foreach (IDisposable t in m_Temporaries) t.Dispose();
            m_Temporaries.Clear();
            UnityEngine.Object.DestroyImmediate(Depth);
            UnityEngine.Object.DestroyImmediate(Camera.gameObject);
        }
    }
}
