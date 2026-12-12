// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Sky.Rendering
{
    /// <summary>One view's cloud targets: trace, reconstruction histories, shadow maps and sky occlusion.</summary>
    internal sealed class SkyViewClouds : IDisposable
    {
        internal sealed class ShadowMap : IDisposable
        {
            public RenderTexture Trace;
            public readonly RenderTexture[] Temporal = new RenderTexture[2];
            public readonly RenderTexture[] Filtered = new RenderTexture[4];
            public int Current;
            // Last frame's light frame, written and read by the temporal kernels.
            public readonly GraphicsBuffer State = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 8, 16);

            public ShadowMap() => Reset();
            public void Reset() => State.SetData(new Vector4[8]);

            public void Dispose()
            {
                State.Dispose();
                SkyViewGpu.Release(ref Trace);
                for (int i = 0; i < Temporal.Length; i++) SkyViewGpu.Release(ref Temporal[i]);
                for (int i = 0; i < Filtered.Length; i++) SkyViewGpu.Release(ref Filtered[i]);
            }
        }

        public RenderTexture Trace, TraceSecondary, TraceDepth;
        public readonly RenderTexture[] Color = new RenderTexture[2], Secondary = new RenderTexture[2], Depth = new RenderTexture[2];
        /// <summary>The noise filter's ping-pong targets and what it left for the compose pass (null: unfiltered).</summary>
        public readonly RenderTexture[] Denoise = new RenderTexture[2], DenoiseSecondary = new RenderTexture[2];
        public Texture ComposeColor, ComposeSecondary;
        public readonly ShadowMap[] Shadows = { new ShadowMap(), new ShadowMap() };
        public RenderTexture SkyAo, SkyAoFiltered;
        /// <summary>Empty-space skipping: per screen tile, where the clouds can start.</summary>
        public RenderTexture StartDistance;

        public void EnsureStartDistance()
        {
            if (StartDistance != null) return;
            StartDistance = new RenderTexture(32, 32, 0, GraphicsFormat.R16_SFloat)
            {
                name = "AgesSkyCloudStartDistance",
                enableRandomWrite = true,
                filterMode = FilterMode.Point,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            StartDistance.Create();
        }

        /// <summary>This frame's maps, read by every sky kernel; null means no clouds shade.</summary>
        public Texture Shadow0, Shadow1, SkyOcclusion;

        /// <summary>(Re)creates an RGBA16F target when the size changed. True when it did.</summary>
        public static bool Ensure(ref RenderTexture t, uint width, uint height, string name)
        {
            int w = (int)Math.Max(width, 1u), h = (int)Math.Max(height, 1u);
            if (t != null && t.width == w && t.height == h) return false;
            SkyViewGpu.Release(ref t);
            t = new RenderTexture(w, h, 0, GraphicsFormat.R16G16B16A16_SFloat)
            {
                name = name,
                enableRandomWrite = true,
                filterMode = FilterMode.Bilinear,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return true;
        }

        public void Dispose()
        {
            SkyViewGpu.Release(ref Trace);
            SkyViewGpu.Release(ref TraceSecondary);
            SkyViewGpu.Release(ref TraceDepth);
            for (int i = 0; i < 2; i++)
            {
                SkyViewGpu.Release(ref Denoise[i]);
                SkyViewGpu.Release(ref DenoiseSecondary[i]);
            }
            for (int i = 0; i < 2; i++)
            {
                SkyViewGpu.Release(ref Color[i]);
                SkyViewGpu.Release(ref Secondary[i]);
                SkyViewGpu.Release(ref Depth[i]);
                Shadows[i].Dispose();
            }
            SkyViewGpu.Release(ref SkyAo);
            SkyViewGpu.Release(ref SkyAoFiltered);
            SkyViewGpu.Release(ref StartDistance);
        }
    }

    /// <summary>
    /// The tiling cloud noise. Seed 0 is shipped as textures; other seeds are
    /// generated on the GPU once.
    /// </summary>
    internal sealed class SkyCloudNoise : IDisposable
    {
        RenderTexture _shape, _detail, _coverage;
        GraphicsBuffer _seed;
        uint _generated;

        public Texture Shape, Detail, Coverage;

        public void Record(CommandBuffer cmd, SkyShaderSet shaders, uint seed)
        {
            if (seed == 0)
            {
                Shape = shaders.cloudShapeNoise;
                Detail = shaders.cloudDetailNoise;
                Coverage = shaders.cloudCoverageMap;
                return;
            }
            if (_shape == null || _generated != seed)
            {
                _generated = seed;
                _shape ??= Create(shaders.cloudShapeNoise.width, shaders.cloudShapeNoise.depth, "AgesSkyCloudShapeNoise");
                _detail ??= Create(shaders.cloudDetailNoise.width, shaders.cloudDetailNoise.depth, "AgesSkyCloudDetailNoise");
                _coverage ??= Create(shaders.cloudCoverageMap.width, 1, "AgesSkyCloudCoverageMap");
                _seed ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, 4);
                _seed.SetData(new[] { seed });

                var cs = shaders.cloudNoise;
                Dispatch(cmd, cs, "AgesSkyCloudShapeNoiseCS", "AgesSkyCloudShapeNoiseUav", _shape, 4);
                Dispatch(cmd, cs, "AgesSkyCloudDetailNoiseCS", "AgesSkyCloudDetailNoiseUav", _detail, 4);
                Dispatch(cmd, cs, "AgesSkyCloudCoverageNoiseCS", "AgesSkyCloudCoverageMapUav", _coverage, 8);
            }
            Shape = _shape;
            Detail = _detail;
            Coverage = _coverage;
        }

        void Dispatch(CommandBuffer cmd, ComputeShader cs, string kernelName, string uav, RenderTexture target, int group)
        {
            int kernel = cs.FindKernel(kernelName);
            cmd.SetComputeBufferParam(cs, kernel, "AgesSkyCloudNoiseSeed", _seed);
            cmd.SetComputeTextureParam(cs, kernel, uav, target);
            int depth = target.dimension == TextureDimension.Tex3D ? (target.volumeDepth + group - 1) / group : 1;
            cmd.DispatchCompute(cs, kernel, (target.width + group - 1) / group, (target.height + group - 1) / group, depth);
        }

        static RenderTexture Create(int size, int depth, string name)
        {
            var d = new RenderTextureDescriptor(size, size)
            {
                graphicsFormat = GraphicsFormat.R8_UNorm,
                enableRandomWrite = true,
                dimension = depth > 1 ? TextureDimension.Tex3D : TextureDimension.Tex2D,
                volumeDepth = depth,
            };
            var t = new RenderTexture(d)
            {
                name = name,
                filterMode = FilterMode.Bilinear,
                wrapMode = TextureWrapMode.Repeat,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        public void Dispose()
        {
            SkyViewGpu.Release(ref _shape);
            SkyViewGpu.Release(ref _detail);
            SkyViewGpu.Release(ref _coverage);
            _seed?.Dispose();
            _seed = null;
        }
    }
}
