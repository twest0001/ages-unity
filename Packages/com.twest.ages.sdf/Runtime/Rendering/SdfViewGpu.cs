// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Sdf.Rendering
{
    /// <summary>One CPU array the library fills and the GPU buffer it is copied to; grows only.</summary>
    internal sealed unsafe class SdfStream<T> : IDisposable where T : unmanaged
    {
        public NativeArray<T> Data;
        public GraphicsBuffer Buffer;
        readonly GraphicsBuffer.Target _target;

        public SdfStream(GraphicsBuffer.Target target = GraphicsBuffer.Target.Structured) => _target = target;

        public void Reserve(uint count)
        {
            int n = (int)Math.Max(count, 1u);
            if (Data.IsCreated && Data.Length >= n) return;
            Dispose();
            n = Mathf.NextPowerOfTwo(n);
            Data = new NativeArray<T>(n, Allocator.Persistent);
            Buffer = new GraphicsBuffer(_target, n, sizeof(T));
        }

        public AgesView View => new AgesView { data = Data.GetUnsafePtr(), count = (ulong)Data.Length, stride = (uint)sizeof(T) };

        public void Upload(uint count)
        {
            if (count > 0) Buffer.SetData(Data, 0, 0, (int)count);
        }

        public void Dispose()
        {
            if (Data.IsCreated) Data.Dispose();
            Buffer?.Dispose();
            Buffer = null;
        }
    }

    /// <summary>The GPU resources of one ages_sdf view.</summary>
    internal sealed unsafe class SdfViewGpu : IDisposable
    {
        public AgesSdfView View;
        public AgesSdfViewResources Sizes;

        public RenderTexture BrickAtlas, PageAtlas, PageTable, Coarse, CoarseScratch;
        public GraphicsBuffer Indirection;
        public readonly GraphicsBuffer Constants =
            new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesSdfGpuConstants));

        public readonly SdfStream<AgesSdfGpuObject> Objects = new SdfStream<AgesSdfGpuObject>();
        public readonly SdfStream<AgesSdfGpuAssetMip> AssetMips = new SdfStream<AgesSdfGpuAssetMip>();
        public readonly SdfStream<AgesSdfWordWrite> IndirectionWrites = new SdfStream<AgesSdfWordWrite>();
        public readonly SdfStream<AgesSdfBrickUpload> BrickUploads = new SdfStream<AgesSdfBrickUpload>();
        public readonly SdfStream<uint> BrickData = new SdfStream<uint>(GraphicsBuffer.Target.Raw);
        public readonly SdfStream<AgesSdfWordWrite> PageTableWrites = new SdfStream<AgesSdfWordWrite>();
        public readonly SdfStream<AgesSdfPageJob> PageJobs = new SdfStream<AgesSdfPageJob>();
        public readonly SdfStream<uint> PageObjects = new SdfStream<uint>();

        bool _allocated;

        /// <summary>Allocates for the sizes the library asked for. True when anything was recreated.</summary>
        public bool Ensure(in AgesSdfViewResources sizes)
        {
            var copy = sizes;
            var old = Sizes;
            if (_allocated && UnsafeUtility.MemCmp(&copy, &old, sizeof(AgesSdfViewResources)) == 0) return false;
            Release();
            Sizes = copy;
            BrickAtlas = Texture(copy.brick_atlas_texels, GraphicsFormat.R8_UNorm, FilterMode.Bilinear, "AgesSdfBrickAtlas");
            PageAtlas = Texture(copy.page_atlas_texels, GraphicsFormat.R8_UNorm, FilterMode.Bilinear, "AgesSdfPageAtlas");
            PageTable = Texture(copy.page_table_texels, GraphicsFormat.R32_UInt, FilterMode.Point, "AgesSdfPageTable");
            Coarse = Texture(copy.mip_texels, GraphicsFormat.R8_UNorm, FilterMode.Bilinear, "AgesSdfCoarse");
            CoarseScratch = Texture(copy.mip_texels, GraphicsFormat.R8_UNorm, FilterMode.Bilinear, "AgesSdfCoarseScratch");
            Indirection = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)Math.Max(copy.indirection_words, 1u), 4);
            _allocated = true;
            return true;
        }

        static RenderTexture Texture(uint* texels, GraphicsFormat format, FilterMode filter, string name)
        {
            var d = new RenderTextureDescriptor((int)Math.Max(texels[0], 1u), (int)Math.Max(texels[1], 1u))
            {
                graphicsFormat = format,
                dimension = TextureDimension.Tex3D,
                volumeDepth = (int)Math.Max(texels[2], 1u),
                enableRandomWrite = true,
                msaaSamples = 1,
            };
            var t = new RenderTexture(d)
            {
                name = name,
                filterMode = filter,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        static void Release(ref RenderTexture t)
        {
            if (t == null) return;
            t.Release();
            CoreUtils.Destroy(t);
            t = null;
        }

        void Release()
        {
            Release(ref BrickAtlas);
            Release(ref PageAtlas);
            Release(ref PageTable);
            Release(ref Coarse);
            Release(ref CoarseScratch);
            Indirection?.Dispose();
            Indirection = null;
            _allocated = false;
        }

        public void Dispose()
        {
            Release();
            Constants.Dispose();
            Objects.Dispose();
            AssetMips.Dispose();
            IndirectionWrites.Dispose();
            BrickUploads.Dispose();
            BrickData.Dispose();
            PageTableWrites.Dispose();
            PageJobs.Dispose();
            PageObjects.Dispose();
        }
    }
}
