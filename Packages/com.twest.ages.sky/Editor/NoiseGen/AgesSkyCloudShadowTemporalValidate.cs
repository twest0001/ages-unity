// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Editor.NoiseGen
{
    /// <summary>
    /// Batch mode with a GPU: -executeMethod Ages.Sky.Editor.NoiseGen.AgesSkyCloudShadowTemporalValidate.Run
    /// Runs the cloud shadow temporal kernel on known data and prints
    /// "AGES-PASS sky cloud shadow temporal" when it uses the new-sample weight and
    /// the history cut angle that the constants carry.
    /// </summary>
    public static class AgesSkyCloudShadowTemporalValidate
    {
        const string ComputePath = "Packages/com.twest.ages.sky/Editor/NoiseGen/AgesSkyCloudShadowTemporalTest.compute";
        const string Kernel = "AgesSkyCloudShadowTemporal0CS";
        const int MapSize = 8;
        const int Scale = 2;       // trace resolution is MapSize / Scale
        const int OffsetX = 1;     // texel of each block that this frame traced
        const int OffsetY = 0;

        // r front depth, g mean extinction, b max optical depth.
        static readonly Vector4 History = new Vector4(2f, 0.5f, 1f, 0f);
        static readonly Vector4 Current = new Vector4(3f, 1.5f, 3f, 0f);

        public static void Run()
        {
            bool passed = Evaluate();
            if (Application.isBatchMode)
                EditorApplication.Exit(passed ? 0 : 1);
        }

        /// <summary>The check without leaving the editor, for a run that does more.</summary>
        public static bool Evaluate()
        {
            bool ok = true;
            try
            {
                var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(ComputePath);
                ok = Check("compute shader loads", shader != null);
                if (ok)
                {
                    foreach (var message in ShaderUtil.GetComputeShaderMessages(shader))
                        if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                            ok = Check($"compile: {message.message} ({message.file}:{message.line})", false);
                }
                if (ok)
                {
                    // Two settings, so that neither value can be a constant in the kernel.
                    // 10 degrees cuts under the first and keeps history under the second.
                    ok &= Case(shader, 0.25f, 5f, 0f, true);
                    ok &= Case(shader, 0.25f, 5f, 2.5f, true);
                    ok &= Case(shader, 0.25f, 5f, 10f, false);
                    ok &= Case(shader, 0.6f, 20f, 10f, true);
                    ok &= Case(shader, 0.6f, 20f, 30f, false);
                }
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                ok = false;
            }
            Debug.Log(ok ? "AGES-PASS sky cloud shadow temporal" : "AGES-FAIL sky cloud shadow temporal");
            return ok;
        }

        static bool Check(string what, bool ok)
        {
            if (!ok) Debug.LogError("AGES-FAIL sky cloud shadow temporal: " + what);
            return ok;
        }

        static unsafe void Identity(ref AgesSkyM4 matrix)
        {
            for (int i = 0; i < 16; i++)
                matrix.m[i] = i % 5 == 0 ? 1f : 0f;
        }

        static AgesSkyF4 F4(float x, float y, float z, float w) => new AgesSkyF4 { x = x, y = y, z = z, w = w };

        static AgesSkyGpuConstants Constants(float weight, float cutDegrees)
        {
            var constants = new AgesSkyGpuConstants();
            constants.view.up = F4(0f, 0f, 1f, 0.001f);      // w: km per host unit
            constants.view.units = F4(1000f, 1f, 1f, 0f);    // x: host units per km
            constants.clouds.shadow_map_size_0 = F4(MapSize, MapSize, 1f / MapSize, 1f / MapSize);
            constants.clouds.shadow_map_tracing_scale_offset_0 = F4(Scale, Scale, OffsetX, OffsetY);
            Identity(ref constants.clouds.shadow_map_light_clip_to_cr_0);
            constants.clouds.shadow_map_light_dir_0 = F4(0f, 0f, -1f, weight);
            constants.clouds.shadow_map_light_pos_0 = F4(0f, 0f, 0f, Mathf.Cos(cutDegrees * Mathf.Deg2Rad));
            return constants;
        }

        // The state the store kernel left last frame: a light turned by 'degrees'.
        static Vector4[] State(float degrees)
        {
            float angle = degrees * Mathf.Deg2Rad;
            return new[]
            {
                new Vector4(1f, 0f, 0f, 0f),   // cr to light clip, rows
                new Vector4(0f, 1f, 0f, 0f),
                new Vector4(0f, 0f, 1f, 0f),
                new Vector4(0f, 0f, 0f, 1f),
                new Vector4(0f, 0f, 0f, 1f),   // light position, w = valid
                new Vector4(Mathf.Sin(angle), 0f, -Mathf.Cos(angle), 0f),
                Vector4.zero,                  // anchor, world
                Vector4.zero                   // camera
            };
        }

        static Texture2D Filled(int size, Vector4 value)
        {
            var texture = new Texture2D(size, size, TextureFormat.RGBAFloat, false, true);
            var texels = new Color[size * size];
            for (int i = 0; i < texels.Length; i++)
                texels[i] = value;
            texture.SetPixels(texels);
            texture.Apply(false);
            return texture;
        }

        static bool Case(ComputeShader shader, float weight, float cutDegrees, float turnDegrees, bool keepsHistory)
        {
            string name = $"weight {weight}, cut {cutDegrees} deg, light turned {turnDegrees} deg";
            Texture2D source = Filled(MapSize / Scale, Current);
            Texture2D history = Filled(MapSize, History);
            var output = new RenderTexture(MapSize, MapSize, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear)
            {
                enableRandomWrite = true
            };
            output.Create();
            var constants = new[] { Constants(weight, cutDegrees) };
            int bytes = System.Runtime.InteropServices.Marshal.SizeOf<AgesSkyGpuConstants>();
            using var constantBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, bytes);
            using var state = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 8, 16);
            try
            {
                constantBuffer.SetData(constants);
                state.SetData(State(turnDegrees));
                int kernel = shader.FindKernel(Kernel);
                shader.SetConstantBuffer("AgesSkyConstants", constantBuffer, 0, bytes);
                shader.SetTexture(kernel, "AgesSkyCloudShadowSource", source);
                shader.SetTexture(kernel, "AgesSkyCloudShadowHistory", history);
                shader.SetTexture(kernel, "AgesSkyCloudShadowUav", output);
                shader.SetBuffer(kernel, "AgesSkyCloudShadowState", state);
                shader.Dispatch(kernel, 1, 1, 1);

                var request = AsyncGPUReadback.Request(output, 0);
                request.WaitForCompletion();
                if (!Check(name + ": reads back", !request.hasError)) return false;
                var texels = request.GetData<Vector4>();

                int wrong = 0;
                string first = null;
                for (int y = 0; y < MapSize; y++)
                for (int x = 0; x < MapSize; x++)
                {
                    Vector4 expected = Current;
                    if (keepsHistory)
                    {
                        bool traced = x % Scale == OffsetX && y % Scale == OffsetY;
                        expected = traced ? Vector4.LerpUnclamped(History, Current, weight) : History;
                        if (traced) expected.x = Current.x; // front depth is not filtered
                    }
                    Vector4 got = texels[y * MapSize + x];
                    if (Vector4.Distance(got, expected) <= 1e-4f) continue;
                    wrong++;
                    first ??= $"texel ({x},{y}) is {got.ToString("F4")}, expected {expected.ToString("F4")}";
                }
                return Check($"{name}: {wrong} texels differ, first {first}", wrong == 0);
            }
            finally
            {
                output.Release();
                UnityEngine.Object.DestroyImmediate(output);
                UnityEngine.Object.DestroyImmediate(source);
                UnityEngine.Object.DestroyImmediate(history);
            }
        }
    }
}
