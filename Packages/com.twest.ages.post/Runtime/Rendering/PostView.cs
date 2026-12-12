// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Post.Rendering
{
    /// <summary>One camera's library view and GPU buffers.</summary>
    internal sealed class PostView : IDisposable
    {
        public AgesPostView handle;
        public readonly GraphicsBuffer constants;
        public readonly GraphicsBuffer exposure;  // 4 floats: exposure, average luminance, valid, 0
        public readonly GraphicsBuffer histogram;
        public readonly Action<AsyncGPUReadbackRequest> onReadback;
        public GraphicsBuffer grid, blurred; // local exposure; one element when it is off
        public GraphicsBuffer tiles, tilesDilated; // depth of field coc tiles
        public GraphicsBuffer scatterCount, scatterArgs, scatterFgList, scatterBgList; // depth of field sprites
        public RenderTexture bokehPos, bokehEdge; // depth of field aperture tables
        public GraphicsBuffer spectrum, kernelSpectrum, bloomStats; // convolution bloom
        public bool kernelValid;
        public float lastExposure;
        public double lastTime;
        public AgesPostFrameOutput output;
        bool _disposed;

        public unsafe PostView()
        {
            constants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesPostGpuConstants));
            exposure = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 4, sizeof(float));
            histogram = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)AgesPostH.AGES_POST_HISTOGRAM_BUCKETS, sizeof(uint));
            exposure.SetData(new float[4]);
            onReadback = OnReadback;
        }

        /// <summary>Sizes the local exposure buffers. Both kernels' bindings must exist even when it is off.</summary>
        public void EnsureLocal(int gridCount, int blurredCount)
        {
            Ensure(ref grid, Mathf.Max(1, gridCount), sizeof(uint));
            Ensure(ref blurred, Mathf.Max(1, blurredCount), sizeof(float));
        }

        /// <summary>Tiles hold four words each: farthest and nearest foreground and background coc.</summary>
        public void EnsureDepthOfField(int tileCount, int maxSprites, int lutSize)
        {
            Ensure(ref tiles, Mathf.Max(4, tileCount * 4), sizeof(uint));
            Ensure(ref tilesDilated, Mathf.Max(4, tileCount * 4), sizeof(uint));
            Ensure(ref scatterCount, 2, sizeof(uint));
            Ensure(ref scatterFgList, Mathf.Max(3, maxSprites * 3), 4 * sizeof(float));
            Ensure(ref scatterBgList, Mathf.Max(3, maxSprites * 3), 4 * sizeof(float));
            if (scatterArgs == null)
                scatterArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments, 8, sizeof(uint));
            EnsureTable(ref bokehPos, lutSize, "AgesPostBokehPos");
            EnsureTable(ref bokehEdge, lutSize, "AgesPostBokehEdge");
        }

        static void EnsureTable(ref RenderTexture table, int size, string name)
        {
            if (table != null && table.width == size) return;
            if (table != null) table.Release();
            table = new RenderTexture(size, size, 0, UnityEngine.Experimental.Rendering.GraphicsFormat.R32G32B32A32_SFloat)
            {
                name = name, enableRandomWrite = true, filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Repeat,
                hideFlags = HideFlags.HideAndDontSave,
            };
            table.Create();
        }

        /// <summary>Sizes the transform buffers; the kernel must be prepared again when they change.</summary>
        public void EnsureBloom(int width, int height)
        {
            int count = 3 * width * height;
            if (spectrum == null || spectrum.count != count) kernelValid = false;
            Ensure(ref spectrum, Mathf.Max(1, count), 2 * sizeof(float));
            Ensure(ref kernelSpectrum, Mathf.Max(1, count), 2 * sizeof(float));
            Ensure(ref bloomStats, 5, 4 * sizeof(float));
        }

        static void Ensure(ref GraphicsBuffer buffer, int count, int stride)
        {
            if (buffer != null && buffer.count == count) return;
            buffer?.Release();
            buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, stride);
        }

        void OnReadback(AsyncGPUReadbackRequest request)
        {
            if (_disposed || request.hasError) return;
            var data = request.GetData<float>();
            if (data.Length > 0 && data[0] > 0f) lastExposure = data[0];
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            constants.Release();
            exposure.Release();
            histogram.Release();
            grid?.Release();
            blurred?.Release();
            tiles?.Release();
            tilesDilated?.Release();
            scatterCount?.Release();
            scatterArgs?.Release();
            scatterFgList?.Release();
            scatterBgList?.Release();
            if (bokehPos != null) { bokehPos.Release(); UnityEngine.Object.DestroyImmediate(bokehPos); }
            if (bokehEdge != null) { bokehEdge.Release(); UnityEngine.Object.DestroyImmediate(bokehEdge); }
            spectrum?.Release();
            kernelSpectrum?.Release();
            bloomStats?.Release();
        }
    }
}
