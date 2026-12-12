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
        }
    }
}
