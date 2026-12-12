// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using NUnit.Framework;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.Universal;
using Ages.Water.Editor;


namespace Ages.Water.Tests
{
    public unsafe class WaterRenderingTests
    {
        const string Shaders = "Packages/com.twest.ages.water/Shaders/";

        [Test]
        public void TileMeshesAreGridsThatHalveDownToAFloor()
        {
            Assert.AreEqual(64, WaterTileMeshes.CellsFor(0));
            Assert.AreEqual(32, WaterTileMeshes.CellsFor(1));
            Assert.AreEqual(4, WaterTileMeshes.CellsFor(4));
            Assert.AreEqual(4, WaterTileMeshes.CellsFor(11));
            var mesh = WaterTileMeshes.Build(8);
            try
            {
                Assert.AreEqual(81, mesh.vertexCount);
                Assert.AreEqual(8 * 8 * 2, (int)(mesh.GetIndexCount(0) / 3));
                foreach (var v in mesh.vertices)
                {
                    Assert.That(v.x, Is.InRange(0f, 1f));
                    Assert.That(v.z, Is.InRange(0f, 1f));
                    Assert.AreEqual(0f, v.y);
                }
            }
            finally { UnityEngine.Object.DestroyImmediate(mesh); }
        }

        [Test]
        public void GpuStructsMatchTheShader()
        {
            // AgesWaterWave and AgesWaterBodyGpu in AgesWaterGerstner.hlsl are 8 words each.
            Assert.AreEqual(32, UnsafeUtility.SizeOf<AgesWaterGpuWave>());
            Assert.AreEqual(32, UnsafeUtility.SizeOf<AgesWaterGpuBody>());
            // AgesWaterTile in the surface shader: 10 words.
            Assert.AreEqual(40, UnsafeUtility.SizeOf<AgesWaterTile>());
        }

        [TestCase("AgesWaterSurface.shader")]
        [TestCase("AgesWaterUnderwater.shader")]
        public void ShadersCompileWithoutErrors(string file)
        {
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(Shaders + "Unity/" + file);
            Assert.IsNotNull(shader, file);
            ShaderUtil.allowAsyncCompilation = false;
            var errors = ShaderUtil.GetShaderMessages(shader).Where(m => m.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                .Select(m => $"{m.file}({m.line}): {m.message}").ToArray();
            Assert.IsEmpty(errors, string.Join("\n", errors));
            Assert.IsTrue(shader.isSupported, file + " is not supported on this device");
            // The message list does not hold errors of keyword variants: build one, which logs them.
            if (SystemInfo.graphicsDeviceType != UnityEngine.Rendering.GraphicsDeviceType.Null)
            {
                var material = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
                try { Assert.IsTrue(material.SetPass(0), file + " pass 0 did not build"); }
                finally { UnityEngine.Object.DestroyImmediate(material); }
            }
        }

        [Test]
        public void TheFeatureFindsItsShadersAndBuildsItsPasses()
        {
            var feature = ScriptableObject.CreateInstance<AgesWaterRendererFeature>();
            try
            {
                feature.Create();
                Assert.IsNotNull(feature.surfaceShader);
                Assert.IsNotNull(feature.underwaterShader);
            }
            finally { UnityEngine.Object.DestroyImmediate(feature); }
        }

        [Test]
        public void ProfileDefaultsGiveBlueGreenWater()
        {
            var p = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            try
            {
                Assert.Greater(p.absorption.r, p.absorption.b, "red is absorbed first");
                Assert.Greater(p.scattering.b, p.scattering.r);
                Assert.That(p.indexOfRefraction, Is.EqualTo(1.33f).Within(0.01f));
                Assert.IsNotNull(AgesWaterMaterialProfile.Default);
            }
            finally { UnityEngine.Object.DestroyImmediate(p); }
        }

        [Test]
        public void EachBodyPacksItsOwnLookAndOverridesApplyOnTopOfTheProfile()
        {
            var lake = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            var river = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            try
            {
                river.scattering = new Color(0.2f, 0.4f, 0.1f);
                river.roughness = 0.5f;
                var looks = new Vector4[2 * AgesWaterLook.Stride];
                AgesWaterLook.Pack(lake, AgesWaterLookOverrides.None, looks, 0);
                AgesWaterLook.Pack(river, AgesWaterLookOverrides.None, looks, 1);
                Assert.AreNotEqual(looks[0], looks[AgesWaterLook.Stride], "different profiles give different looks");
                Assert.AreEqual(lake.roughness, looks[4].x, 1e-6f);
                Assert.AreEqual(0.5f, looks[AgesWaterLook.Stride + 4].x, 1e-6f);

                var o = AgesWaterLookOverrides.None;
                o.overrideRoughness = true; o.roughness = 0.9f;
                o.overrideClarity = true; o.murkiness = 2f;
                o.overrideReflections = true; o.screenSpaceReflections = false;
                o.overrideCaustics = true; o.causticStrength = 0f;
                AgesWaterLook.Pack(lake, o, looks, 0);
                Assert.AreEqual(0.9f, looks[4].x, 1e-6f);
                Assert.AreEqual(lake.scattering.linear.b * 2f, looks[0].z, 1e-5f, "murkiness scales scattering");
                Assert.AreEqual(lake.absorption.linear.r * 2f, looks[1].x, 1e-5f, "and absorption");
                Assert.AreEqual(0f, looks[6].z, "reflections off");
                Assert.AreEqual(0f, looks[5].z, "caustics overridden to zero");

                // A body from before overrides existed (all zero) takes the profile unchanged.
                AgesWaterLook.Pack(lake, default, looks, 0);
                Assert.AreEqual(lake.roughness, looks[4].x, 1e-6f);
                Assert.AreEqual(lake.scattering.linear.b, looks[0].z, 1e-6f);
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(lake);
                UnityEngine.Object.DestroyImmediate(river);
            }
        }

        [Test]
        public void ABodyUsesItsOwnProfileElseTheSurfacesElseTheDefaults()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var surface = new GameObject("Surface").AddComponent<AgesWaterSurface>();
            var own = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            var shared = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            try
            {
                var lake = new GameObject("Lake").AddComponent<AgesLake>();
                Assert.AreSame(AgesWaterMaterialProfile.Default, surface.ProfileOf(lake));
                surface.profile = shared;
                Assert.AreSame(shared, surface.ProfileOf(lake));
                lake.materialProfile = own;
                Assert.AreSame(own, surface.ProfileOf(lake));
                Assert.AreSame(shared, surface.ProfileOf(null));
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(own);
                UnityEngine.Object.DestroyImmediate(shared);
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
        }

        [Test]
        public void RiverAndCausticAndReflectionDefaultsAreOn()
        {
            var p = ScriptableObject.CreateInstance<AgesWaterMaterialProfile>();
            try
            {
                Assert.IsTrue(p.caustics);
                Assert.IsTrue(p.screenSpaceReflections);
                Assert.Greater(p.flowStretch, 1f, "ripples stretch along a current");
                var looks = new Vector4[AgesWaterLook.Stride];
                AgesWaterLook.Pack(p, AgesWaterLookOverrides.None, looks, 0);
                Assert.Greater(looks[5].z, 0f);
                Assert.Greater(looks[6].z, 0f);
                Assert.GreaterOrEqual(looks[7].x, 4f);
            }
            finally { UnityEngine.Object.DestroyImmediate(p); }
        }

        [Test]
        public void TheValidatorAsksForASurfaceAndTheFixAddsIt()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var go = new GameObject("Lake");
            go.AddComponent<AgesLake>();
            Assert.That(WaterValidation.Surface(null).Select(i => i.Message), Has.Some.Contains("no Water Surface"));
            var issue = WaterValidation.Surface(null).First();
            Assert.IsNotNull(issue.Fix, "the issue offers a fix");
            issue.Fix();
            Assert.IsNotNull(UnityEngine.Object.FindAnyObjectByType<AgesWaterSurface>());
            Assert.IsEmpty(WaterValidation.Surface(null).Where(i => i.Message.Contains("no Water Surface")));
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        }

        // The wave sum the shader evaluates, run on the GPU, against the CPU query: the drawn
        // surface and the surface things float on are the same one.
        [Test]
        public void TheShaderWaveSumMatchesTheCpuQuery()
        {
            if (!SystemInfo.supportsComputeShaders || SystemInfo.graphicsDeviceType == UnityEngine.Rendering.GraphicsDeviceType.Null)
                Assert.Ignore("no compute shaders on this device");
            Assert.IsTrue(WaterSystem.TryOpen(), WaterSystem.Error);
            var probe = AssetDatabase.LoadAssetAtPath<ComputeShader>("Packages/com.twest.ages.water/Tests/Editor/AgesWaterGerstnerProbe.compute");
            Assert.IsNotNull(probe);

            var handle = WaterSystem.Handle;
            handle.Complete();
            ref var api = ref handle.Api;
            var ctx = handle.Context;
            var worldDesc = new AgesWaterWorldDesc { size = (uint)sizeof(AgesWaterWorldDesc), version = AgesWaterH.AGES_WATER_WORLD_DESC_VERSION };
            AgesCore.Check(api.default_world(ctx, &worldDesc), "default_world");
            AgesWaterWorld world;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &world), "world_create");
            AgesWaterWaves set = default;
            GraphicsBuffer waveBuffer = null, bodyBuffer = null, pointBuffer = null, resultBuffer = null;
            try
            {
                var wave = new AgesWaterWave { dir_x = 0.8f, dir_y = 0.6f, wavelength_m = 14f, amplitude_m = 0.7f, steepness = 0.5f };
                AgesCore.Check(api.waves_create_explicit(ctx, &wave, 1, &set), "waves_create_explicit");
                var points = stackalloc AgesWaterSplinePoint[4];
                var corners = new[] { new Vector3(-300, 0, -300), new Vector3(-300, 0, 300), new Vector3(300, 0, 300), new Vector3(300, 0, -300) };
                for (int i = 0; i < 4; ++i) points[i] = new AgesWaterSplinePoint { position = WaterSystem.V(corners[i]), depth = 1000f };
                var body = new AgesWaterBodyDesc { size = (uint)sizeof(AgesWaterBodyDesc), version = AgesWaterH.AGES_WATER_BODY_DESC_VERSION };
                AgesCore.Check(api.default_body(ctx, AgesWaterH.AGES_WATER_BODY_LAKE, &body), "default_body");
                body.points = points;
                body.point_count = 4;
                body.waves = set;
                AgesWaterBody lake;
                AgesCore.Check(api.body_create(ctx, world, &body, &lake), "body_create");

                uint bodies = 0, waves = 0;
                api.gpu_data(ctx, world, null, 0, &bodies, null, 0, &waves);
                Assert.AreEqual(1u, bodies);
                Assert.AreEqual(1u, waves);
                var gpuBody = new AgesWaterGpuBody[1];
                var gpuWave = new AgesWaterGpuWave[1];
                fixed (AgesWaterGpuBody* b = gpuBody)
                fixed (AgesWaterGpuWave* w = gpuWave)
                    AgesCore.Check(api.gpu_data(ctx, world, b, 1, &bodies, w, 1, &waves), "gpu_data");
                const double time = 1.3;
                gpuWave[0]._pad0 = (float)Math.IEEERemainder(gpuWave[0].angular_speed * time, 2.0 * Math.PI);

                const int count = 64;
                var xy = new Vector2[count];
                for (int i = 0; i < count; ++i) xy[i] = new Vector2(-40f + (i % 8) * 9.7f, -35f + (i / 8) * 8.9f); // (forward, right)
                waveBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, 32);
                bodyBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, 32);
                pointBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, 8);
                resultBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, 16);
                waveBuffer.SetData(gpuWave);
                bodyBuffer.SetData(gpuBody);
                pointBuffer.SetData(xy);
                int kernel = probe.FindKernel("Probe");
                probe.SetBuffer(kernel, "_AgesWaterWaves", waveBuffer);
                probe.SetBuffer(kernel, "_AgesWaterBodies", bodyBuffer);
                probe.SetBuffer(kernel, "_Points", pointBuffer);
                probe.SetBuffer(kernel, "_Result", resultBuffer);
                probe.SetFloat("_Attenuation", 1f);
                probe.Dispatch(kernel, 1, 1, 1);
                var result = new Vector4[count];
                resultBuffer.GetData(result);

                double worst = 0;
                for (int i = 0; i < count; ++i)
                {
                    // Where the shader puts this grid vertex, and the height it gives there.
                    var at = new Vector3(xy[i].y + result[i].x, 0f, xy[i].x + result[i].z);
                    var p = WaterSystem.V(at);
                    AgesWaterSample sample;
                    AgesCore.Check(api.query(ctx, world, time, &p, 1, AgesWaterH.AGES_WATER_QUERY_WAVES, &sample), "query");
                    worst = Math.Max(worst, Math.Abs(sample.wave_height - result[i].y));
                    Assert.That(result[i].w, Is.GreaterThan(0f).And.LessThanOrEqualTo(1f), "unit normal, pointing up");
                }
                Assert.Less(worst, 0.04 * 0.7, "shader and CPU surfaces differ by " + worst + " m");
            }
            finally
            {
                waveBuffer?.Release(); bodyBuffer?.Release(); pointBuffer?.Release(); resultBuffer?.Release();
                api.world_destroy(ctx, world);
                if (set.id != 0) api.waves_destroy(ctx, set);
            }
        }
    }
}
