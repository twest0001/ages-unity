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

        static readonly int s_GatherLists = Shader.PropertyToID("_AgesPostScatterList");
        static readonly int s_BokehEdgeIn = Shader.PropertyToID("_AgesPostBokehEdge");
        static readonly int s_BokehPosIn = Shader.PropertyToID("_AgesPostBokehPos");
        static readonly int s_BokehPosOut = Shader.PropertyToID("_AgesPostBokehPosOut");
        static readonly int s_BokehEdgeOut = Shader.PropertyToID("_AgesPostBokehEdgeOut");
        static readonly int s_TilesRead = Shader.PropertyToID("_AgesPostTilesRead");
        static readonly int s_ScatterCount = Shader.PropertyToID("_AgesPostScatterCount");
        static readonly int s_ScatterArgs = Shader.PropertyToID("_AgesPostScatterArgs");
        static readonly int s_ScatterFgList = Shader.PropertyToID("_AgesPostScatterFgList");
        static readonly int s_ScatterBgList = Shader.PropertyToID("_AgesPostScatterBgList");
        static readonly int s_ScatterFg = Shader.PropertyToID("_AgesPostScatterFg");
        static readonly int s_ScatterBg = Shader.PropertyToID("_AgesPostScatterBg");
        static readonly int s_OcclusionOut = Shader.PropertyToID("_AgesPostOcclusionOut");
        static readonly int s_Occlusion = Shader.PropertyToID("_AgesPostOcclusion");
        static readonly int s_UseOcclusion = Shader.PropertyToID("_AgesPostUseOcclusion");
        static readonly int s_Hole = Shader.PropertyToID("_AgesPostHole");
        static readonly int s_HoleOut = Shader.PropertyToID("_AgesPostHoleOut");
        static readonly int s_Lens = Shader.PropertyToID("_AgesPostLens");
        static readonly int s_Lens2 = Shader.PropertyToID("_AgesPostLens2");
        static readonly MaterialPropertyBlock s_Properties = new MaterialPropertyBlock();

        public struct DepthOfField
        {
            public ComputeShader shader;
            /// <summary>Draws the scattered bokeh sprites; null leaves the scatter layers empty.</summary>
            public Material scatterMaterial;
            public GraphicsBuffer constants, tiles, tilesDilated, scatterCount, scatterArgs, scatterFgList, scatterBgList;
            public RenderTexture bokehPos, bokehEdge;
            /// <summary>The same texture as occlusion, as a texture object for the sprite draw.</summary>
            public Texture occlusionTexture;
            public RenderTargetIdentifier source, depth, gather, gather2, background, foreground, background2, foreground2,
                scatterFg, scatterBg, hole, occlusion, target;
            public int width, height, gatherWidth, gatherHeight, tileWidth, tileHeight;
            /// <summary>Capacity of each sprite list; 0 turns scattering off.</summary>
            public int maxSprites;
            public Vector4 lens, lens2;
        }

        public static void Run(CommandBuffer cmd, in DepthOfField d)
        {
            var cs = d.shader;
            cmd.SetComputeConstantBufferParam(cs, s_Constants, d.constants, 0, sizeof(AgesPostGpuConstants));
            cmd.SetComputeVectorParam(cs, s_Lens, d.lens);
            cmd.SetComputeVectorParam(cs, s_Lens2, d.lens2);
            int gx = (d.gatherWidth + 7) / 8, gy = (d.gatherHeight + 7) / 8;
            int tx = (d.tileWidth + 7) / 8, ty = (d.tileHeight + 7) / 8;
            int lut = d.bokehPos.width;

            int tables = cs.FindKernel("BuildBokehTables");
            cmd.SetComputeTextureParam(cs, tables, s_BokehPosOut, d.bokehPos);
            cmd.SetComputeTextureParam(cs, tables, s_BokehEdgeOut, d.bokehEdge);
            cmd.DispatchCompute(cs, tables, (lut + 7) / 8, (lut + 7) / 8, 1);

            int setup = cs.FindKernel("Setup");
            cmd.SetComputeTextureParam(cs, setup, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, setup, s_Depth, d.depth);
            cmd.SetComputeTextureParam(cs, setup, s_GatherOut, d.gather);
            cmd.DispatchCompute(cs, setup, gx, gy, 1);

            int clear = cs.FindKernel("TileClear");
            cmd.SetComputeBufferParam(cs, clear, s_Tiles, d.tiles);
            cmd.SetComputeBufferParam(cs, clear, s_TilesDilated, d.tilesDilated);
            cmd.DispatchCompute(cs, clear, (d.tileWidth * d.tileHeight * 4 + 63) / 64, 1, 1);

            int flatten = cs.FindKernel("TileFlatten");
            cmd.SetComputeTextureParam(cs, flatten, s_GatherIn, d.gather);
            cmd.SetComputeBufferParam(cs, flatten, s_Tiles, d.tiles);
            cmd.DispatchCompute(cs, flatten, gx, gy, 1);

            int dilate = cs.FindKernel("TileDilate");
            cmd.SetComputeBufferParam(cs, dilate, s_Tiles, d.tiles);
            cmd.SetComputeBufferParam(cs, dilate, s_TilesDilated, d.tilesDilated);
            cmd.DispatchCompute(cs, dilate, tx, ty, 1);

            // Scatter selection moves the light of bright, widely blurred pixels from the gather input to sprites.
            int scatterClear = cs.FindKernel("ScatterClear");
            cmd.SetComputeBufferParam(cs, scatterClear, s_ScatterCount, d.scatterCount);
            cmd.DispatchCompute(cs, scatterClear, 1, 1, 1);

            int select = cs.FindKernel("ScatterSelect");
            cmd.SetComputeTextureParam(cs, select, s_GatherIn, d.gather);
            cmd.SetComputeTextureParam(cs, select, s_GatherOut, d.gather2);
            cmd.SetComputeBufferParam(cs, select, s_ScatterCount, d.scatterCount);
            cmd.SetComputeBufferParam(cs, select, s_ScatterFgList, d.scatterFgList);
            cmd.SetComputeBufferParam(cs, select, s_ScatterBgList, d.scatterBgList);
            cmd.DispatchCompute(cs, select, gx, gy, 1);

            int args = cs.FindKernel("ScatterArgs");
            cmd.SetComputeBufferParam(cs, args, s_ScatterCount, d.scatterCount);
            cmd.SetComputeBufferParam(cs, args, s_ScatterArgs, d.scatterArgs);
            cmd.DispatchCompute(cs, args, 1, 1, 1);

            int foreground = cs.FindKernel("GatherForeground");
            cmd.SetComputeTextureParam(cs, foreground, s_GatherIn, d.gather2);
            cmd.SetComputeTextureParam(cs, foreground, s_BokehPosIn, d.bokehPos);
            cmd.SetComputeBufferParam(cs, foreground, s_TilesRead, d.tilesDilated);
            cmd.SetComputeTextureParam(cs, foreground, s_ForegroundOut, d.foreground);
            cmd.DispatchCompute(cs, foreground, gx, gy, 1);

            int background = cs.FindKernel("GatherBackground");
            cmd.SetComputeTextureParam(cs, background, s_GatherIn, d.gather2);
            cmd.SetComputeTextureParam(cs, background, s_BokehPosIn, d.bokehPos);
            cmd.SetComputeBufferParam(cs, background, s_TilesRead, d.tilesDilated);
            cmd.SetComputeTextureParam(cs, background, s_BackgroundOut, d.background);
            cmd.SetComputeTextureParam(cs, background, s_OcclusionOut, d.occlusion);
            cmd.DispatchCompute(cs, background, gx, gy, 1);

            int holeFilling = cs.FindKernel("GatherHoleFilling");
            cmd.SetComputeTextureParam(cs, holeFilling, s_GatherIn, d.gather2);
            cmd.SetComputeTextureParam(cs, holeFilling, s_BokehPosIn, d.bokehPos);
            cmd.SetComputeBufferParam(cs, holeFilling, s_TilesRead, d.tilesDilated);
            cmd.SetComputeTextureParam(cs, holeFilling, s_HoleOut, d.hole);
            cmd.DispatchCompute(cs, holeFilling, gx, gy, 1);

            int post = cs.FindKernel("Postfilter");
            cmd.SetComputeTextureParam(cs, post, s_Background, d.background);
            cmd.SetComputeTextureParam(cs, post, s_Foreground, d.foreground);
            cmd.SetComputeTextureParam(cs, post, s_BackgroundOut, d.background2);
            cmd.SetComputeTextureParam(cs, post, s_ForegroundOut, d.foreground2);
            cmd.DispatchCompute(cs, post, gx, gy, 1);

            DrawScatter(cmd, d, 0, d.scatterFg, d.scatterFgList);
            DrawScatter(cmd, d, 1, d.scatterBg, d.scatterBgList);

            int recombine = cs.FindKernel("Recombine");
            cmd.SetComputeTextureParam(cs, recombine, s_Source, d.source);
            cmd.SetComputeTextureParam(cs, recombine, s_Depth, d.depth);
            cmd.SetComputeTextureParam(cs, recombine, s_Background, d.background2);
            cmd.SetComputeTextureParam(cs, recombine, s_Foreground, d.foreground2);
            cmd.SetComputeTextureParam(cs, recombine, s_Hole, d.hole);
            cmd.SetComputeTextureParam(cs, recombine, s_ScatterFg, d.scatterFg);
            cmd.SetComputeTextureParam(cs, recombine, s_ScatterBg, d.scatterBg);
            cmd.SetComputeTextureParam(cs, recombine, s_Output, d.target);
            cmd.DispatchCompute(cs, recombine, (d.width + 7) / 8, (d.height + 7) / 8, 1);
        }

        // Kept across Play mode and freed before a reload; a reset would orphan the buffer.
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static GraphicsBuffer s_StandInList;

        /// <summary>Binds a small stand-in under the scatter list's global name, so a graphics API that checks a shader's buffers
        /// before the real list exists (the first draw, a preview or probe camera) finds one instead of skipping the draw.
        /// The real list still overrides it through the material and property block.</summary>
        public static void BindStandIns()
        {
            if (s_StandInList == null || !s_StandInList.IsValid())
            {
                s_StandInList?.Release();
                s_StandInList = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3, 16);
                ReleaseStandInsLater();
            }
            Shader.SetGlobalBuffer(s_GatherLists, s_StandInList);
        }

        static void ReleaseStandInsLater()
        {
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += ReleaseStandIns;
            UnityEditor.EditorApplication.quitting += ReleaseStandIns;
#else
            Application.quitting += ReleaseStandIns;
#endif
        }

        static void ReleaseStandIns()
        {
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= ReleaseStandIns;
            UnityEditor.EditorApplication.quitting -= ReleaseStandIns;
#else
            Application.quitting -= ReleaseStandIns;
#endif
            s_StandInList?.Release();
            s_StandInList = null;
        }

        // One additive draw of a sprite list into its layer texture; the texture is cleared first, so an empty list leaves black.
        static void DrawScatter(CommandBuffer cmd, in DepthOfField d, int pass, RenderTargetIdentifier target, GraphicsBuffer list)
        {
            cmd.SetRenderTarget(target);
            cmd.ClearRenderTarget(false, true, Color.clear);
            if (d.scatterMaterial == null || d.maxSprites <= 0 || list == null || d.scatterArgs == null || !list.IsValid()) return;
            // Bound three ways (global, material, block) so no backend can see the draw without its list.
            cmd.SetGlobalBuffer(s_GatherLists, list);
            d.scatterMaterial.SetBuffer(s_GatherLists, list);
            s_Properties.Clear();
            s_Properties.SetConstantBuffer(s_Constants, d.constants, 0, sizeof(AgesPostGpuConstants));
            s_Properties.SetBuffer(s_GatherLists, list);
            s_Properties.SetTexture(s_BokehEdgeIn, d.bokehEdge);
            s_Properties.SetTexture(s_Occlusion, d.occlusionTexture);
            s_Properties.SetFloat(s_UseOcclusion, pass == 1 ? 1f : 0f);
            s_Properties.SetVector(s_Lens, d.lens);
            s_Properties.SetVector(s_Lens2, d.lens2);
            cmd.DrawProceduralIndirect(Matrix4x4.identity, d.scatterMaterial, pass, MeshTopology.Triangles, d.scatterArgs,
                pass * 4 * sizeof(uint), s_Properties);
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
