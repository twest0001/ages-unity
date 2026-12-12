// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Editor.NoiseGen
{
    /// <summary>
    /// Batch mode: -executeMethod Ages.Sky.Editor.NoiseGen.AgesSkyCloudNoiseValidate.Run
    /// Prints "AGES-PASS sky noise determinism" and, with a GPU, "AGES-PASS sky noise gpu".
    /// </summary>
    public static class AgesSkyCloudNoiseValidate
    {
        const string ComputePath = "Packages/com.twest.ages.sky/ShaderLibrary/Clouds/AgesSkyCloudNoise.compute";

        public static void Run()
        {
            bool ok = true;
            try
            {
                const uint seed = AgesSkyCloudNoiseAssets.DefaultSeed;
                byte[] shape = AgesSkyCloudNoise.Shape(seed);
                byte[] detail = AgesSkyCloudNoise.Detail(seed);
                byte[] coverage = AgesSkyCloudNoise.Coverage(seed);
                byte[] blue = AgesSkyCloudNoise.BlueNoise(seed);

                ok &= Check("shape repeats for a seed", Same(shape, AgesSkyCloudNoise.Shape(seed)));
                ok &= Check("detail repeats for a seed", Same(detail, AgesSkyCloudNoise.Detail(seed)));
                ok &= Check("coverage repeats for a seed", Same(coverage, AgesSkyCloudNoise.Coverage(seed)));
                ok &= Check("blue noise repeats for a seed", Same(blue, AgesSkyCloudNoise.BlueNoise(seed)));
                ok &= Check("shape changes with the seed", !Same(shape, AgesSkyCloudNoise.Shape(seed + 1)));
                ok &= Check("detail changes with the seed", !Same(detail, AgesSkyCloudNoise.Detail(seed + 1)));
                ok &= Check("coverage changes with the seed", !Same(coverage, AgesSkyCloudNoise.Coverage(seed + 1)));
                ok &= Check("blue noise changes with the seed", !Same(blue, AgesSkyCloudNoise.BlueNoise(seed + 1)));
                ok &= Check("blue noise uses every value equally", Uniform(blue));

                ok &= Committed(AgesSkyCloudNoiseAssets.ShapePath, shape);
                ok &= Committed(AgesSkyCloudNoiseAssets.DetailPath, detail);
                ok &= Committed(AgesSkyCloudNoiseAssets.CoveragePath, coverage);
                ok &= Committed(AgesSkyCloudNoiseAssets.BlueNoisePath, blue);

                Debug.Log(ok ? "AGES-PASS sky noise determinism" : "AGES-FAIL sky noise determinism");

                if (SystemInfo.supportsComputeShaders && SystemInfo.graphicsDeviceType != GraphicsDeviceType.Null)
                {
                    bool gpu = Gpu(seed, shape, detail, coverage);
                    Debug.Log(gpu ? "AGES-PASS sky noise gpu" : "AGES-FAIL sky noise gpu");
                    ok &= gpu;
                }
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Debug.Log("AGES-FAIL sky noise determinism: exception");
                ok = false;
            }
            if (Application.isBatchMode)
                EditorApplication.Exit(ok ? 0 : 1);
        }

        static bool Check(string what, bool ok)
        {
            if (!ok) Debug.LogError("AGES-FAIL sky noise: " + what);
            return ok;
        }

        static bool Same(byte[] a, byte[] b) => ((ReadOnlySpan<byte>)a).SequenceEqual(b);

        static bool Uniform(byte[] texels)
        {
            var count = new int[256];
            foreach (byte t in texels) count[t]++;
            foreach (int c in count)
                if (c != texels.Length / 256) return false;
            return true;
        }

        static bool Committed(string path, byte[] expected)
        {
            var texture = AssetDatabase.LoadAssetAtPath<Texture>(path);
            NativeArray<byte> data = texture is Texture3D volume ? volume.GetPixelData<byte>(0)
                : texture is Texture2D plane ? plane.GetPixelData<byte>(0)
                : default;
            bool ok = data.IsCreated && data.Length == expected.Length;
            for (int i = 0; ok && i < expected.Length; i++)
                ok = Math.Abs(data[i] - expected[i]) <= 1; // rounding may differ between CPUs
            return Check(path + " matches the generator", ok);
        }

        static bool Gpu(uint seed, byte[] shape, byte[] detail, byte[] coverage)
        {
            var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(ComputePath);
            if (!Check("compute shader loads", shader != null)) return false;
            using var seeds = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, sizeof(uint));
            seeds.SetData(new[] { seed });

            bool ok = Dispatch(shader, seeds, "AgesSkyCloudShapeNoiseCS", "AgesSkyCloudShapeNoiseUav",
                               AgesSkyCloudNoise.ShapeSize, AgesSkyCloudNoise.ShapeSize, 4, shape);
            ok &= Dispatch(shader, seeds, "AgesSkyCloudDetailNoiseCS", "AgesSkyCloudDetailNoiseUav",
                           AgesSkyCloudNoise.DetailSize, AgesSkyCloudNoise.DetailSize, 4, detail);
            ok &= Dispatch(shader, seeds, "AgesSkyCloudCoverageNoiseCS", "AgesSkyCloudCoverageMapUav",
                           AgesSkyCloudNoise.CoverageSize, 1, 8, coverage);
            return ok;
        }

        static bool Dispatch(ComputeShader shader, GraphicsBuffer seeds, string kernelName, string output,
                             int size, int depth, int group, byte[] expected)
        {
            var target = new RenderTexture(size, size, 0, RenderTextureFormat.R8, RenderTextureReadWrite.Linear)
            {
                enableRandomWrite = true,
                dimension = depth > 1 ? TextureDimension.Tex3D : TextureDimension.Tex2D,
                volumeDepth = depth
            };
            target.Create();
            try
            {
                int kernel = shader.FindKernel(kernelName);
                shader.SetBuffer(kernel, "AgesSkyCloudNoiseSeed", seeds);
                shader.SetTexture(kernel, output, target);
                shader.Dispatch(kernel, size / group, size / group, depth > 1 ? depth / group : 1);

                var request = AsyncGPUReadback.Request(target, 0);
                request.WaitForCompletion();
                if (!Check(kernelName + " reads back", !request.hasError)) return false;

                long difference = 0;
                int i = 0;
                for (int layer = 0; layer < request.layerCount; layer++)
                {
                    NativeArray<byte> data = request.GetData<byte>(layer);
                    for (int t = 0; t < data.Length && i < expected.Length; t++, i++)
                        difference += Math.Abs(data[t] - expected[i]);
                }
                double mean = difference / (double)expected.Length;
                Debug.Log($"AGES sky noise: {kernelName} mean difference from the CPU {mean:F3}/255 over {i} texels");
                return Check(kernelName + " matches the CPU", i == expected.Length && mean < 1.0);
            }
            finally
            {
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }
    }
}
