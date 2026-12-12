// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Runs the pipeline through URP's RenderGraph the way the shadows
// renderer feature does, with no casters: pages get marked and allocated, the
// feedback comes back, and the empty shadow map leaves everything lit.
using Ages.Shadows.Gpu;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Tests.Gpu
{
    static class VsmRenderGraphCheck
    {
        sealed class Pass : ScriptableRenderPass
        {
            public VsmRig Rig;
            public RTHandle Output;
            public int Frames;

            public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
            {
                var resources = frameData.Get<UniversalResourceData>();
                var camera = frameData.Get<UniversalCameraData>();
                IAgesVsmPagePipeline pipeline = Rig.Pipeline;
                AgesVsmFrameContext ctx = Rig.Context;
                ctx.CameraData = camera;
                ctx.Camera = camera.camera;
                ctx.FrameNumber = (uint)++Frames;

                int n = Rig.Levels.Length;
                var constants = new NativeArray<uint>(Rig.MakeConstants(ctx.FrameNumber).Words, Allocator.Temp);
                var ids = new NativeArray<uint>(n, Allocator.Temp);
                var records = new NativeArray<byte>(n * AgesVsmConstants.ProjectionRecordSize, Allocator.Temp);
                Rig.FillRecords(ids, records);
                var upload = new AgesVsmFrameUpload
                {
                    Constants = constants,
                    ProjectionIds = ids,
                    ProjectionRecords = records,
                    NextData = Frames > 1 ? Rig.NextData(0, 0) : default,
                    DynamicPrimitiveBits = new NativeArray<uint>(2, Allocator.Temp),
                    PrevGpuDataValid = Frames > 1,
                };
                pipeline.BeginFrame(renderGraph, ctx, upload);
                TextureHandle depth = resources.cameraDepthTexture, normals = resources.cameraNormalsTexture;
                pipeline.RecordPageSetup(renderGraph, ctx, depth, normals);
                pipeline.RecordPostRaster(renderGraph, ctx);
                pipeline.RecordProjectionDirectional(renderGraph, ctx, VsmRig.FirstId, depth, normals,
                                                     renderGraph.ImportTexture(Output));
            }
        }

        public static string Run()
        {
            var root = new GameObject("vsm render graph scene") { hideFlags = HideFlags.HideAndDontSave };
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.SetParent(root.transform);
            // Only the +z side of the view has geometry, so that a flipped image would show
            // up as pages requested on the other side.
            floor.transform.localScale = new Vector3(10f, 0.1f, 5f);
            floor.transform.position = new Vector3(0f, -0.05f, 2.6f);
            const int size = 256;
            var target = new RenderTexture(size, size, 32, GraphicsFormat.R8G8B8A8_UNorm);
            var output = new RenderTexture(size, size, 0, GraphicsFormat.R8_UNorm) { enableRandomWrite = true };
            output.Create();

            using var rig = new VsmRig(16, 16, 4, size, size);
            var pass = new Pass
            {
                Rig = rig,
                Output = RTHandles.Alloc(output),
                renderPassEvent = RenderPassEvent.AfterRenderingOpaques,
            };
            pass.ConfigureInput(ScriptableRenderPassInput.Depth | ScriptableRenderPassInput.Normal);
            rig.Camera.enabled = true;
            rig.Camera.targetTexture = target;

            void Enqueue(ScriptableRenderContext context, Camera camera)
            {
                if (camera == rig.Camera) camera.GetUniversalAdditionalCameraData().scriptableRenderer.EnqueuePass(pass);
            }

            RenderPipelineManager.beginCameraRendering += Enqueue;
            try
            {
                var request = new UniversalRenderPipeline.SingleCameraRequest { destination = target };
                for (int i = 0; i < 3; i++) RenderPipeline.SubmitRenderRequest(rig.Camera, request);
                AsyncGPUReadback.WaitAllRequests();

                if (pass.Frames < 3) return "the pass was recorded " + pass.Frames + " times";
                if (!rig.Pipeline.TryGetFeedback(out AgesVsmGpuFeedback feedback)) return "no feedback was read back";
                int used = (int)rig.Desc.max_physical_pages - feedback.free_physical_pages;
                if (used <= 0) return "no pages in use (" + feedback.free_physical_pages + " free)";
                if (!rig.Pipeline.HasCacheData) return "the third frame did not reuse the cache";
                uint[] requests = VsmRig.Read(rig.Pipeline.Resources.RequestFlags[rig.Pipeline.CurrentIndex]);
                int tableWidth = (int)rig.Desc.page_table_width, floorSide = 0, otherSide = 0;
                for (int i = 0; i < requests.Length; i++)
                {
                    if (requests[i] == 0u) continue;
                    if (i / tableWidth >= 64) floorSide++;
                    else otherSide++;
                }
                if (floorSide == 0 || otherSide != 0)
                    return "requested pages: " + floorSide + " on the floor's side, " + otherSide + " on the empty side";
                uint[] stats = rig.Stats();
                if (stats[15] != 0u) return "a still view allocated " + stats[15] + " new pages";

                var read = AsyncGPUReadback.Request(output, 0);
                read.WaitForCompletion();
                int lit = 0;
                foreach (byte value in read.GetData<byte>())
                    if (value > 250) lit++;
                Debug.Log("AGES-INFO render graph: " + used + " pages in use, " + lit + " of " + size * size + " pixels lit");
                return lit < size * size * 0.99f ? "empty shadow map left only " + lit + " pixels lit" : null;
            }
            finally
            {
                RenderPipelineManager.beginCameraRendering -= Enqueue;
                rig.Camera.targetTexture = null;
                RTHandles.Release(pass.Output);
                target.Release();
                output.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(output);
                Object.DestroyImmediate(root);
            }
        }
    }
}
