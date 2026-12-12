// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Sdf.Tests
{
    /// <summary>
    /// Struct sizes, compute kernels, and a baked cube queried through SdfWorld across a hot swap:
    ///   -executeMethod Ages.Sdf.Tests.Validate.Run
    /// Needs a GPU device for the kernel check (no -nographics).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class Validate
    {
        const string Shaders = "Packages/com.twest.ages.sdf/Shaders/Unity/";

        static int s_Failures;

        public static void Run()
        {
            int failed = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failed == 0 ? 0 : 1);
        }

        public static int RunChecks()
        {
            s_Failures = 0;
            Section("sdf.layout", Layout);
            Section("sdf.shaders", Kernels);
            Section("sdf.query", Query);
            return s_Failures;
        }

        static void Section(string name, Action body)
        {
            int before = s_Failures;
            try { body(); }
            catch (Exception e) { Fail(name + ": " + e); }
            Debug.Log((s_Failures == before ? "AGES-PASS " : "AGES-FAIL ") + name);
        }

        static void Fail(string what)
        {
            ++s_Failures;
            Debug.LogError("AGES-FAIL " + what);
        }

        static void Expect(bool ok, string what)
        {
            if (!ok) Fail(what);
        }

        // The sizes ages_sdf.h asserts for what crosses the boundary.
        static void Layout()
        {
            Expect(sizeof(AgesSdfGpuObject) == 144, "gpu_object size");
            Expect(sizeof(AgesSdfGpuAssetMip) == 48, "gpu_asset_mip size");
            Expect(sizeof(AgesSdfGpuConstants) == 384, "gpu_constants size");
            Expect(sizeof(AgesSdfBrickUpload) == 8, "brick_upload size");
            Expect(sizeof(AgesSdfWordWrite) == 8, "word_write size");
            Expect(sizeof(AgesSdfPageJob) == 32, "page_job size");
            Expect(sizeof(AgesSdfViewResources) == 72, "view_resources size");
            Expect(sizeof(AgesSdfFrameBuffers) == 200, "frame_buffers size");
        }

        static void Kernels()
        {
            Kernel("AgesSdfUpload.compute", "AgesSdfUploadBricks", "AgesSdfWriteIndirection", "AgesSdfWritePageTable");
            Kernel("AgesSdfGlobal.compute", "AgesSdfCompositePages", "AgesSdfCoarseFromPages", "AgesSdfCoarsePropagate");
            Kernel("AgesSdfDebug.compute", "AgesSdfDebugGlobal");
        }

        static void Kernel(string file, params string[] kernels)
        {
            var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(Shaders + file);
            if (shader == null)
            {
                Fail(file + " did not load");
                return;
            }
            foreach (var m in ShaderUtil.GetComputeShaderMessages(shader))
                if (m.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    Fail($"{file}:{m.line} {m.message}");
            foreach (var kernel in kernels)
                Expect(shader.HasKernel(kernel), file + " lacks " + kernel);
        }

        static void Query()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            if (!SdfSystem.TryOpen())
            {
                Fail("library: " + SdfSystem.Error);
                return;
            }
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(primitive);

            var asset = ScriptableObject.CreateInstance<SdfMeshAsset>();
            asset.SetBake(Bake(mesh), default);
            var worldObject = new GameObject("world");
            var cube = new GameObject("cube");
            try
            {
                var world = worldObject.AddComponent<SdfWorld>();
                cube.AddComponent<SdfOccluder>().Asset = asset;
                world.Sync();

                Expect(world.TryDistance(new Vector3(2f, 0f, 0f), 10f, out var outside), "no distance outside");
                Expect(Mathf.Abs(outside.distance - 1.5f) < 0.1f, $"distance outside: {outside.distance}, want 1.5");
                Expect(world.TryDistance(new Vector3(0.45f, 0f, 0f), 10f, out var inside), "no distance inside");
                // Only the narrow band (4 voxels) is stored: deeper inside a mesh the value reads positive.
                Expect(inside.distance < 0f, $"distance just inside the face: {inside.distance}, want negative");
                Expect(world.Raycast(new Ray(new Vector3(3f, 0f, 0f), Vector3.left), 10f, out var hit), "ray missed");
                Expect(Mathf.Abs(hit.t - 2.5f) < 0.1f, $"ray hit at {hit.t}, want 2.5");

                // A hot swap: the binding registers the mesh into the new image and
                // the scene, instance and answers come across.
                var scene = world.Scene.id;
                uint generation = SdfSystem.Handle.Generation;
                var record = HotSwap.Swap("sdf");
                Expect(record != null && record.Succeeded, "swap failed: " + (record == null ? "not run" : record.Report.result.ToString()));
                Expect(SdfSystem.Handle.Generation == generation + 1, "the generation did not advance");
                world.Sync();
                Expect(world.Scene.id == scene, "the scene handle changed");
                Expect(world.TryDistance(new Vector3(2f, 0f, 0f), 10f, out var after) && after.distance == outside.distance &&
                       after.instance.id == outside.instance.id, "distance changed across the swap");
            }
            finally
            {
                Object.DestroyImmediate(cube);
                Object.DestroyImmediate(worldObject);
                Object.DestroyImmediate(asset);
            }
        }

        public static byte[] Bake(Mesh mesh)
        {
            var handle = SdfSystem.Handle;
            var positions = new NativeArray<Vector3>(mesh.vertices, Allocator.TempJob);
            var triangles = mesh.triangles;
            var indices = new NativeArray<uint>(triangles.Length, Allocator.TempJob);
            for (int i = 0; i < triangles.Length; ++i) indices[i] = (uint)triangles[i];
            try
            {
                var settings = new AgesSdfBakeSettings
                {
                    size = (uint)sizeof(AgesSdfBakeSettings),
                    version = AgesSdfH.AGES_SDF_BAKE_SETTINGS_VERSION,
                };
                AgesCore.Check(handle.Api.default_bake_settings(handle.Context, &settings), "default_bake_settings");
                var input = new AgesSdfMeshInput
                {
                    size = (uint)sizeof(AgesSdfMeshInput),
                    version = AgesSdfH.AGES_SDF_MESH_INPUT_VERSION,
                    positions = AgesCore.ReadView(positions),
                    indices = AgesCore.ReadView(indices),
                };
                AgesSdfBake bake;
                AgesCore.Check(handle.Api.bake_begin(handle.Context, &input, &settings, &bake), "bake_begin");
                try
                {
                    var info = new AgesSdfBakeInfo
                    {
                        size = (uint)sizeof(AgesSdfBakeInfo),
                        version = AgesSdfH.AGES_SDF_BAKE_INFO_VERSION,
                    };
                    AgesCore.Check(handle.Api.bake_info(handle.Context, bake, &info), "bake_info");
                    AgesCore.Check(handle.Api.bake_run(handle.Context, bake, 0, info.total_cells), "bake_run");
                    ulong size = 0;
                    AgesCore.Check(handle.Api.bake_finish(handle.Context, bake, &size), "bake_finish");
                    var blob = new byte[checked((int)size)];
                    fixed (byte* data = blob)
                    {
                        var view = new AgesView { data = data, count = size, stride = 1 };
                        AgesCore.Check(handle.Api.bake_read(handle.Context, bake, &view), "bake_read");
                    }
                    return blob;
                }
                finally { handle.Api.bake_destroy(handle.Context, bake); }
            }
            finally
            {
                positions.Dispose();
                indices.Dispose();
            }
        }
    }
}
