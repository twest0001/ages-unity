// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RendererUtils;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Vt.Rendering
{
    /// <summary>
    /// Draws the "AgesVtFeedback" passes at low resolution and reads the result back.
    /// The target holds the complement of each feedback word, so that a cleared pixel
    /// (0) is an empty word.
    /// </summary>
    sealed class AgesVtFeedbackPass : ScriptableRenderPass
    {
        const int MaxInFlight = 3;

        class DrawData
        {
            public RendererListHandle list;
            public float mipBias;
            public Matrix4x4 view, projection, jittered;
        }

        class ReadData
        {
            public RenderTexture target;
            public Action<AsyncGPUReadbackRequest> done;
        }

        public int factor = 8;
        RenderTexture _target;
        int _jitterIndex;
        RTHandle _handle;
        readonly Queue<ulong> _frames = new Queue<ulong>(MaxInFlight);
        readonly Action<AsyncGPUReadbackRequest> _done;

        public AgesVtFeedbackPass() => _done = OnReadback;

        public void Dispose()
        {
            _handle?.Release();
            _handle = null;
            CoreUtils.Destroy(_target);
            _target = null;
        }

        void OnReadback(AsyncGPUReadbackRequest request)
        {
            ulong frame = _frames.Count > 0 ? _frames.Dequeue() : 0;
            if (!request.hasError) AgesVtWorld.SubmitFeedback(request.GetData<uint>(), frame);
        }

        static float Halton(int index, int radix)
        {
            float result = 0f, fraction = 1f;
            for (; index > 0; index /= radix)
            {
                fraction /= radix;
                result += fraction * (index % radix);
            }
            return result;
        }

        void Ensure(int width, int height)
        {
            if (_target != null && _target.width == width && _target.height == height && _target.IsCreated()) return;
            _handle?.Release();
            CoreUtils.Destroy(_target);
            _target = new RenderTexture(new RenderTextureDescriptor(width, height, GraphicsFormat.R32_UInt, GraphicsFormat.None))
            {
                name = "AgesVtFeedback",
                filterMode = FilterMode.Point,
                hideFlags = HideFlags.HideAndDontSave,
            };
            _target.Create();
            _handle = RTHandles.Alloc(_target);
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            if (_frames.Count >= MaxInFlight) return;
            var cameraData = frameData.Get<UniversalCameraData>();
            var rendering = frameData.Get<UniversalRenderingData>();
            int width = Mathf.Max(1, cameraData.cameraTargetDescriptor.width / factor);
            int height = Mathf.Max(1, cameraData.cameraTargetDescriptor.height / factor);
            Ensure(width, height);
            var color = renderGraph.ImportTexture(_handle);
            var depth = renderGraph.CreateTexture(new TextureDesc(width, height)
            {
                name = "AgesVtFeedbackDepth",
                format = GraphicsFormat.D32_SFloat,
            });

            using (var builder = renderGraph.AddRasterRenderPass<DrawData>("AGES Virtual Texture feedback", out var data))
            {
                var list = new RendererListDesc(new ShaderTagId("AgesVtFeedback"), rendering.cullResults, cameraData.camera)
                {
                    renderQueueRange = RenderQueueRange.opaque,
                    sortingCriteria = SortingCriteria.CommonOpaque,
                };
                data.list = renderGraph.CreateRendererList(list);
                data.mipBias = -Mathf.Log(factor, 2f);   // derivatives are that much larger here
                builder.UseRendererList(data.list);
                // Move the samples within a feedback pixel from frame to frame, so that
                // all of the screen pixels it stands for get their turn. A translation
                // in clip space does it for perspective and orthographic cameras.
                _jitterIndex = _jitterIndex % 8 + 1;
                var offset = new Vector3((Halton(_jitterIndex, 2) - 0.5f) * 2f / width,
                                         (Halton(_jitterIndex, 3) - 0.5f) * 2f / height, 0f);
                data.view = cameraData.GetViewMatrix();
                data.projection = cameraData.GetProjectionMatrix();
                data.jittered = Matrix4x4.Translate(offset) * data.projection;
                builder.SetRenderAttachment(color, 0);
                builder.SetRenderAttachmentDepth(depth);
                builder.AllowPassCulling(false);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc(static (DrawData d, RasterGraphContext context) =>
                {
                    context.cmd.ClearRenderTarget(true, true, Color.clear);
                    context.cmd.SetGlobalFloat(AgesVtIds.FeedbackMipBias, d.mipBias);
                    context.cmd.SetViewProjectionMatrices(d.view, d.jittered);
                    context.cmd.DrawRendererList(d.list);
                    context.cmd.SetViewProjectionMatrices(d.view, d.projection);
                });
            }

            using (var builder = renderGraph.AddUnsafePass<ReadData>("AGES Virtual Texture readback", out var data))
            {
                data.target = _target;
                data.done = _done;
                _frames.Enqueue(AgesVtWorld.Frame);
                builder.UseTexture(color);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (ReadData d, UnsafeGraphContext context) =>
                    CommandBufferHelpers.GetNativeCommandBuffer(context.cmd).RequestAsyncReadback(d.target, 0, d.done));
            }
        }
    }
}
