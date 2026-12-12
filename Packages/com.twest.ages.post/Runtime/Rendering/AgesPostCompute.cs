// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Post.Rendering
{
    /// <summary>
    /// The dispatch sequences of depth of field and convolution bloom, on plain
    /// resources so the render pass and the tests run the same code.
    /// </summary>
    internal static unsafe class AgesPostCompute
    {
        static readonly int s_Constants = Shader.PropertyToID("AgesPostConstants");
        static readonly int s_Source = Shader.PropertyToID("_AgesPostSource");
        static readonly int s_Output = Shader.PropertyToID("_AgesPostOutput");
        static readonly int s_Depth = Shader.PropertyToID("_AgesPostDepth");
        static readonly int s_GatherIn = Shader.PropertyToID("_AgesPostGatherIn");
        static readonly int s_GatherOut = Shader.PropertyToID("_AgesPostGatherOut");
        static readonly int s_Background = Shader.PropertyToID("_AgesPostBackground");
        static readonly int s_Foreground = Shader.PropertyToID("_AgesPostForeground");
        static readonly int s_BackgroundOut = Shader.PropertyToID("_AgesPostBackgroundOut");
        static readonly int s_ForegroundOut = Shader.PropertyToID("_AgesPostForegroundOut");
        static readonly int s_Tiles = Shader.PropertyToID("_AgesPostTiles");
        static readonly int s_TilesDilated = Shader.PropertyToID("_AgesPostTilesDilated");
        static readonly int s_Spectrum = Shader.PropertyToID("_AgesPostSpectrum");
        static readonly int s_SpectrumB = Shader.PropertyToID("_AgesPostSpectrumB");
        static readonly int s_BloomStats = Shader.PropertyToID("_AgesPostBloomStats");
        static readonly int s_KernelTexture = Shader.PropertyToID("_AgesPostKernelTexture");
        static readonly int s_Dirt = Shader.PropertyToID("_AgesPostDirt");
        static readonly int s_FftParams = Shader.PropertyToID("_AgesFftParams");
        static readonly int s_BloomFlags = Shader.PropertyToID("_AgesBloomFlags");
        static readonly int[] s_FftArguments = new int[4];

        public struct DepthOfField
        {
            public ComputeShader shader;
            public GraphicsBuffer constants, tiles, tilesDilated;
            public RenderTargetIdentifier source, depth, gather, background, foreground, background2, foreground2, target;
            public int width, height, gatherWidth, gatherHeight, tileWidth, tileHeight;
        }

        public static void Run(CommandBuffer cmd, in DepthOfField d)
        {
            var cs = d.shader;
            cmd.SetComputeConstantBufferParam(cs, s_Constants, d.constants, 0, sizeof(AgesPostGpuConstants));
            int gx = (d.gatherWidth + 7) / 8, gy = (d.gatherHeight + 7) / 8;
            int tx = (d.tileWidth + 7) / 8, ty = (d.tileHeight + 7) / 8;

            int setup = cs.FindKernel("Setup");
            cmd.SetComputeTextureParam(cs, setup, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, setup, s_Depth, d.depth);
            cmd.SetComputeTextureParam(cs, setup, s_GatherOut, d.gather);
            cmd.DispatchCompute(cs, setup, gx, gy, 1);

            int clear = cs.FindKernel("TileClear");
            cmd.SetComputeBufferParam(cs, clear, s_Tiles, d.tiles);
            cmd.SetComputeBufferParam(cs, clear, s_TilesDilated, d.tilesDilated);
            cmd.DispatchCompute(cs, clear, (d.tileWidth * d.tileHeight * 2 + 63) / 64, 1, 1);

            int flatten = cs.FindKernel("TileFlatten");
            cmd.SetComputeTextureParam(cs, flatten, s_GatherIn, d.gather);
            cmd.SetComputeBufferParam(cs, flatten, s_Tiles, d.tiles);
            cmd.DispatchCompute(cs, flatten, gx, gy, 1);

            int dilate = cs.FindKernel("TileDilate");
            cmd.SetComputeBufferParam(cs, dilate, s_Tiles, d.tiles);
            cmd.SetComputeBufferParam(cs, dilate, s_TilesDilated, d.tilesDilated);
            cmd.DispatchCompute(cs, dilate, tx, ty, 1);

            int gather = cs.FindKernel("Gather");
            cmd.SetComputeTextureParam(cs, gather, s_GatherIn, d.gather);
            cmd.SetComputeBufferParam(cs, gather, s_TilesDilated, d.tilesDilated);
            cmd.SetComputeTextureParam(cs, gather, s_BackgroundOut, d.background);
            cmd.SetComputeTextureParam(cs, gather, s_ForegroundOut, d.foreground);
            cmd.DispatchCompute(cs, gather, gx, gy, 1);

            int post = cs.FindKernel("Postfilter");
            cmd.SetComputeTextureParam(cs, post, s_Background, d.background);
            cmd.SetComputeTextureParam(cs, post, s_Foreground, d.foreground);
            cmd.SetComputeTextureParam(cs, post, s_BackgroundOut, d.background2);
            cmd.SetComputeTextureParam(cs, post, s_ForegroundOut, d.foreground2);
            cmd.DispatchCompute(cs, post, gx, gy, 1);

            int recombine = cs.FindKernel("Recombine");
            cmd.SetComputeTextureParam(cs, recombine, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, recombine, s_Depth, d.depth);
            cmd.SetComputeTextureParam(cs, recombine, s_Background, d.background2);
            cmd.SetComputeTextureParam(cs, recombine, s_Foreground, d.foreground2);
            cmd.SetComputeTextureParam(cs, recombine, s_Output, d.target);
            cmd.DispatchCompute(cs, recombine, (d.width + 7) / 8, (d.height + 7) / 8, 1);
        }

        public struct Bloom
        {
            public ComputeShader shader;
            public GraphicsBuffer constants, spectrum, kernelSpectrum, stats;
            public RenderTargetIdentifier source, target;
            public Texture kernelTexture, dirtTexture;
            public int width, height, fftWidth, fftHeight;
            public bool rebuildKernel;
        }

        /// <summary>The transform of every colour channel: rows, then columns. Inverse is not normalised.</summary>
        public static void Fft(CommandBuffer cmd, ComputeShader cs, GraphicsBuffer buffer, int fftWidth, int fftHeight, bool inverse)
        {
            int fft = cs.FindKernel("Fft");
            cmd.SetComputeBufferParam(cs, fft, s_Spectrum, buffer);
            s_FftArguments[0] = 0; s_FftArguments[1] = inverse ? 1 : 0;
            cmd.SetComputeIntParams(cs, s_FftParams, s_FftArguments);
            cmd.DispatchCompute(cs, fft, fftHeight, 3, 1);
            s_FftArguments[0] = 1;
            cmd.SetComputeIntParams(cs, s_FftParams, s_FftArguments);
            cmd.DispatchCompute(cs, fft, fftWidth, 3, 1);
        }

        public static void Run(CommandBuffer cmd, in Bloom d)
        {
            var cs = d.shader;
            cmd.SetComputeConstantBufferParam(cs, s_Constants, d.constants, 0, sizeof(AgesPostGpuConstants));
            int gx = (d.fftWidth + 7) / 8, gy = (d.fftHeight + 7) / 8;
            uint flags = (d.kernelTexture != null ? 1u : 0u) | (d.dirtTexture != null ? 2u : 0u);
            cmd.SetComputeIntParams(cs, s_BloomFlags, (int)flags, 0, 0, 0);
            Texture fallback = Texture2D.blackTexture;

            if (d.rebuildKernel)
            {
                int resample = cs.FindKernel("KernelResample");
                cmd.SetComputeBufferParam(cs, resample, s_Spectrum, d.kernelSpectrum);
                cmd.SetComputeTextureParam(cs, resample, s_KernelTexture, d.kernelTexture != null ? d.kernelTexture : fallback);
                cmd.DispatchCompute(cs, resample, gx, gy, 1);

                int stats = cs.FindKernel("KernelStats");
                cmd.SetComputeBufferParam(cs, stats, s_Spectrum, d.kernelSpectrum);
                cmd.SetComputeBufferParam(cs, stats, s_BloomStats, d.stats);
                cmd.DispatchCompute(cs, stats, 1, 1, 1);

                int finish = cs.FindKernel("KernelFinish");
                cmd.SetComputeBufferParam(cs, finish, s_Spectrum, d.kernelSpectrum);
                cmd.SetComputeBufferParam(cs, finish, s_BloomStats, d.stats);
                cmd.DispatchCompute(cs, finish, gx, gy, 1);

                Fft(cmd, cs, d.kernelSpectrum, d.fftWidth, d.fftHeight, false);
            }

            int input = cs.FindKernel("BloomInput");
            cmd.SetComputeTextureParam(cs, input, s_Source, d.source);
            cmd.SetComputeBufferParam(cs, input, s_Spectrum, d.spectrum);
            cmd.DispatchCompute(cs, input, gx, gy, 1);

            Fft(cmd, cs, d.spectrum, d.fftWidth, d.fftHeight, false);

            int multiply = cs.FindKernel("Multiply");
            cmd.SetComputeBufferParam(cs, multiply, s_Spectrum, d.spectrum);
            cmd.SetComputeBufferParam(cs, multiply, s_SpectrumB, d.kernelSpectrum);
            cmd.DispatchCompute(cs, multiply, gx, gy, 1);

            Fft(cmd, cs, d.spectrum, d.fftWidth, d.fftHeight, true);

            int apply = cs.FindKernel("BloomApply");
            cmd.SetComputeTextureParam(cs, apply, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, apply, s_Output, d.target);
            cmd.SetComputeTextureParam(cs, apply, s_Dirt, d.dirtTexture != null ? d.dirtTexture : fallback);
            cmd.SetComputeBufferParam(cs, apply, s_Spectrum, d.spectrum);
            cmd.SetComputeBufferParam(cs, apply, s_BloomStats, d.stats);
            cmd.DispatchCompute(cs, apply, (d.width + 7) / 8, (d.height + 7) / 8, 1);
        }
    }
}
