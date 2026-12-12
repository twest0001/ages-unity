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

        public void EnsureDepthOfField(int tileCount)
        {
            Ensure(ref tiles, Mathf.Max(2, tileCount * 2), sizeof(uint));
            Ensure(ref tilesDilated, Mathf.Max(2, tileCount * 2), sizeof(uint));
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
            spectrum?.Release();
            kernelSpectrum?.Release();
            bloomStats?.Release();
        }
    }
}
