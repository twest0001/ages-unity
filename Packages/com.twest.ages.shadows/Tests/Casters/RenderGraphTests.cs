// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: both backends' RecordRaster inside a real URP camera render,
// over imported handles as the page pipeline provides them.
using Ages.Shadows.Casters;
using Ages.Shadows.Casters.Clusters;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;
using VirtualGeometry;
using Object = UnityEngine.Object;

namespace Ages.Shadows.Tests.Casters
{
    static class RenderGraphTests
    {
        sealed class RasterPass : ScriptableRenderPass
        {
            public IAgesVsmCasterBackend[] Backends;
            public AgesVsmFrameContext Context;
            public RTHandle Pool, Table, Flags;
            public GraphicsBuffer Constants, Views, Instances, Dynamic, Rects;
            public int Recorded;

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
            {
                Context.CameraData = frameData.Get<UniversalCameraData>();
                Context.Constants = rg.ImportBuffer(Constants);
                Context.RasterViewBuffer = rg.ImportBuffer(Views);
                Context.Instances = rg.ImportBuffer(Instances);
                Context.DynamicPrimitives = rg.ImportBuffer(Dynamic);
                Context.UncachedPageRects = rg.ImportBuffer(Rects);
                Context.PhysicalPool = rg.ImportTexture(Pool);
                Context.PageTable = rg.ImportTexture(Table);
                Context.PageFlags = rg.ImportTexture(Flags);
                foreach (var backend in Backends)
                    backend.RecordRaster(rg, Context);
                Recorded++;
            }
        }

        public static unsafe void RecordRasterInAUrpFrame()
        {
            using var scene = new MeshScene();
            // A mesh cube on the left, the same cube as a VG cluster on the right.
            var cube = scene.Primitive(PrimitiveType.Cube, new Vector3(-3f, 0.4f, 0.5f), new Vector3(15, 30, 5),
                                       new Vector3(3, 2, 3));
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            var at = Matrix4x4.TRS(new Vector3(3f, -0.3f, -0.5f), Quaternion.Euler(10, 55, 20), new Vector3(3, 1.5f, 4));
            int vg = VGScene.AddInstance(MeshCasterTests.AsClusters(mesh), at);

            var clusters = new AgesVsmClusterCasters();
            var view = TestView.Down(Vector2.zero, 8f, -8f, 8f, SyntheticPages.Mip, SyntheticPages.VsmId);
            using var pages = SyntheticPages.Identity();
            using var pool = new TestPool(SyntheticPages.Size, SyntheticPages.Size, 1);
            using var views = Gpu.Structured(new[] { view.ToRecord() });
            using var bits = Gpu.Structured(new uint[4]);
            var camera = new GameObject("camera").AddComponent<Camera>();
            var target = new RenderTexture(64, 64, 24);
            camera.targetTexture = target;
            camera.enabled = false;
            RasterPass pass = null;
            void Enqueue(ScriptableRenderContext _, Camera c)
            {
                if (c == camera)
                    c.GetUniversalAdditionalCameraData().scriptableRenderer.EnqueuePass(pass);
            }
            try
            {
                clusters.SyncCasters(scene.Registry);
                scene.Sync();
                pass = new RasterPass
                {
                    renderPassEvent = RenderPassEvent.BeforeRenderingShadows,
                    Backends = new IAgesVsmCasterBackend[] { clusters, scene.Backend },
                    Context = new AgesVsmFrameContext
                    {
                        Camera = camera,
                        RasterViews = new[] { view.ToRecord() },
                        RasterViewCount = 1,
                        ShadowMapSlots = SyntheticPages.VsmId + 1,
                        InstanceCount = scene.Instances.count,
                    },
                    Pool = RTHandles.Alloc(pool.Texture),
                    Table = RTHandles.Alloc(pages.Table),
                    Flags = RTHandles.Alloc(pages.Flags),
                    Constants = pages.Constants,
                    Views = views,
                    Instances = scene.Instances,
                    Dynamic = bits,
                    Rects = pages.Rects,
                };
                RenderPipelineManager.beginCameraRendering += Enqueue;
                camera.Render();
                AsyncGPUReadback.WaitAllRequests();
                CasterValidator.Require(pass.Recorded > 0, "the URP frame did not record the pass");

                var reference = new ReferenceRaster(SyntheticPages.Size);
                MeshCasterTests.Reference(reference, view, MeshCasterTests.World(mesh.vertices, cube.transform.localToWorldMatrix),
                                          mesh.triangles);
                MeshCasterTests.Reference(reference, view, MeshCasterTests.World(mesh.vertices, at), mesh.triangles);
                CasterValidator.Note(MeshCasterTests.Compare("both backends in a URP frame", pool.Read(0), reference, 100000));

                uint drawn = clusters.LastStats[AgesVsmH.AGES_VSM_STAT_CLUSTERS_SW];
                uint instances = scene.Backend.LastStats[AgesVsmH.AGES_VSM_STAT_MESH_INSTANCES_DRAWN];
                CasterValidator.Require(drawn == 1 && instances > 0,
                                        $"stats: {drawn} clusters drawn, {instances} mesh draw instances");
            }
            finally
            {
                RenderPipelineManager.beginCameraRendering -= Enqueue;
                camera.targetTexture = null;
                target.Release();
                Object.DestroyImmediate(target);
                pass?.Pool?.Release();
                pass?.Table?.Release();
                pass?.Flags?.Release();
                clusters.Dispose();
                VGScene.RemoveInstance(vg);
            }
        }
    }
}
