// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Editor.NoiseGen
{
    /// <summary>
    /// Batch mode with a GPU: -executeMethod Ages.Sky.Editor.NoiseGen.AgesSkyCloudFeatureValidate.Run
    /// Prints "AGES-PASS sky cloud local lights" and "AGES-PASS sky cloud empty space skipping".
    /// </summary>
    public static class AgesSkyCloudFeatureValidate
    {
        const string ComputePath = "Packages/com.twest.ages.sky/Editor/NoiseGen/AgesSkyCloudFeatureTest.compute";
        const float Extinction = 0.004f;    // 1/m
        const float LightDistance = 500f;   // m, and host units
        const int ShadowSteps = 12;
        const float SliceKm = 40f / 64f;    // empty space skipping froxel depth

        public static void Run()
        {
            bool ok = Evaluate();
            if (Application.isBatchMode)
                EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The checks without leaving the editor, for a run that does more.</summary>
        public static bool Evaluate()
        {
            bool lights = false, skipping = false;
            try
            {
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(ComputePath);
                if (shader == null)
                    Debug.LogError("sky cloud features: the test compute shader does not load");
                else
                {
                    lights = LocalLights(shader);
                    skipping = SkipSteps(shader);
                    skipping &= EmptySpace(shader);
                }
            }
            catch (Exception e)
            {
                Debug.LogException(e);
            }
            Debug.Log(lights ? "AGES-PASS sky cloud local lights" : "AGES-FAIL sky cloud local lights");
            Debug.Log(skipping ? "AGES-PASS sky cloud empty space skipping" : "AGES-FAIL sky cloud empty space skipping");
            return lights && skipping;
        }

        static bool Check(string what, bool ok)
        {
            if (!ok) Debug.LogError("sky cloud features: " + what);
            return ok;
        }

        static AgesSkyF4 F4(float x, float y, float z, float w) => new AgesSkyF4 { x = x, y = y, z = z, w = w };

        // One host unit is a metre, +Z is up, and the camera is inside a cloud
        // layer that reaches far past every point the tests look at.
        static unsafe AgesSkyGpuConstants Constants(uint shadowSteps)
        {
            var c = new AgesSkyGpuConstants();
            c.view.up = F4(0f, 0f, 1f, 0.001f);
            c.view.units = F4(1000f, 1f, 1f, 0f);
            // Every viewport point maps to (x, y, 1): a ray with no zero direction.
            c.view.clip_to_cr_unjittered.m[0] = 1f;
            c.view.clip_to_cr_unjittered.m[5] = 1f;
            c.view.clip_to_cr_unjittered.m[14] = 1f;
            c.view.clip_to_cr_unjittered.m[15] = 1f;
            c.clouds.layer = F4(6360f, 6300f, 6500f, 1f);
            c.clouds.layer_center_km = F4(0f, 0f, -6360f, 0f);
            c.clouds.features.z = shadowSteps;
            return c;
        }

        static GraphicsBuffer Bind(ComputeShader shader, uint shadowSteps)
        {
            int bytes = Marshal.SizeOf<AgesSkyGpuConstants>();
            var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, bytes);
            buffer.SetData(new[] { Constants(shadowSteps) });
            shader.SetConstantBuffer("AgesSkyConstants", buffer, 0, bytes);
            return buffer;
        }

        static void Cloud(ComputeShader shader, float extinction, float minDistance, float maxX)
        {
            shader.SetFloat("AgesTestExtinction", extinction);
            shader.SetFloat("AgesTestMinDistance", minDistance);
            shader.SetFloat("AgesTestMaxX", maxX);
        }

        static bool LocalLights(ComputeShader shader)
        {
            bool ok = true;
            int kernel = shader.FindKernel("AgesSkyCloudLocalLightTestCS");
            using var output = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3, 16);
            shader.SetBuffer(kernel, "AgesTestOutput", output);
            shader.SetVector("AgesTestLight", new Vector4(1f, 0f, 0f, LightDistance));
            // 4 pi times the expected unshadowed result, so the phase cancels.
            var illuminance = new Vector3(1f, 0.5f, 0.25f);
            // Two lights: the second gives no light and must add nothing.
            shader.SetVector("AgesTestIlluminance", new Vector4(illuminance.x * 4f * Mathf.PI,
                illuminance.y * 4f * Mathf.PI, illuminance.z * 4f * Mathf.PI, 2f));

            // maxX 250 leaves cloud on the near half of the way to the light.
            foreach (var (steps, maxX, cloudMetres) in new[]
                     {
                         (ShadowSteps, 1e9f, LightDistance), (ShadowSteps, 250f, 250f), (0, 1e9f, 0f)
                     })
            {
                Cloud(shader, Extinction, 0f, maxX);
                using var constants = Bind(shader, (uint)steps);
                shader.Dispatch(kernel, 1, 1, 1);
                var got = new Vector4[3];
                output.GetData(got);
                float[] scale = { 1f, 0.5f, 0.25f };
                for (int ms = 0; ms < 3; ms++)
                {
                    Vector3 expected = illuminance * Mathf.Exp(-Extinction * scale[ms] * cloudMetres);
                    ok &= Check($"{steps} shadow steps, {cloudMetres} m of cloud, octave {ms}: " +
                                $"{((Vector3)got[ms]).ToString("F4")}, expected {expected.ToString("F4")}",
                                Vector3.Distance(got[ms], expected) < 2e-4f);
                }
            }
            return ok;
        }

        static bool SkipSteps(ComputeShader shader)
        {
            // start distance, t, step, expected steps
            var cases = new[]
            {
                new Vector4(1000f, 250f, 100f, 7f), new Vector4(100f, 250f, 100f, 0f),
                new Vector4(1000f, 250f, 0f, 0f), new Vector4(1000f, 1000f, 100f, 0f),
                new Vector4(1000f, 0f, 250f, 4f)
            };
            int kernel = shader.FindKernel("AgesSkyCloudSkipStepsTestCS");
            using var input = new GraphicsBuffer(GraphicsBuffer.Target.Structured, cases.Length, 16);
            using var output = new GraphicsBuffer(GraphicsBuffer.Target.Structured, cases.Length, 16);
            input.SetData(cases);
            shader.SetBuffer(kernel, "AgesTestInput", input);
            shader.SetBuffer(kernel, "AgesTestOutput", output);
            shader.Dispatch(kernel, cases.Length, 1, 1);
            var got = new Vector4[cases.Length];
            output.GetData(got);
            bool ok = true;
            for (int i = 0; i < cases.Length; i++)
                ok &= Check($"skip case {i}: {got[i].x} steps, expected {cases[i].w}", got[i].x == cases[i].w);
            return ok;
        }

        static bool EmptySpace(ComputeShader shader)
        {
            const int size = 4;
            int kernel = shader.FindKernel("AgesSkyCloudEmptySpaceSkippingCS");
            var target = new RenderTexture(size, size, 0, RenderTextureFormat.RFloat, RenderTextureReadWrite.Linear)
            {
                enableRandomWrite = true
            };
            target.Create();
            bool ok = true;
            try
            {
                using var constants = Bind(shader, 0u);
                shader.SetTexture(kernel, "AgesSkyCloudStartDistanceUav", target);
                // extinction, cloud start in metres, expected start distance in km.
                // A froxel samples both its faces, so the cloud at 10.3 slices
                // is first seen by froxel 10.
                foreach (var (extinction, start, expected) in new[]
                         {
                             (Extinction, 10.3f * SliceKm * 1000f, 10f * SliceKm),
                             (Extinction, 0f, 0f),
                             (Extinction, 1e9f, 40f),
                             (0f, 0f, 40f)
                         })
                {
                    Cloud(shader, extinction, start, 1e9f);
                    shader.Dispatch(kernel, size, size, 1);
                    var request = AsyncGPUReadback.Request(target, 0);
                    request.WaitForCompletion();
                    if (!Check("start distance reads back", !request.hasError)) return false;
                    var texels = request.GetData<float>();
                    for (int i = 0; i < size * size; i++)
                    {
                        if (Mathf.Abs(texels[i] - expected) < 1e-4f) continue;
                        ok = Check($"cloud from {start} m, extinction {extinction}: texel {i} starts at " +
                                   $"{texels[i]} km, expected {expected}", false);
                        break;
                    }
                }
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
            return ok;
        }
    }
}
