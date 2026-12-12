// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Per-camera GPU resources: this frame's working textures and buffers, and the
// two-deep histories the next frame reads.
using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace Ages.ManyLight
{
    sealed class AgesManyLightResources : IDisposable
    {
        public Vector2Int viewSize, downsampledSize, sampleSize, tiles;
        public int cellWords, coarseCellWords;
        public Vector3Int grid, coarseGrid;
        public int frame;

        public RenderTexture downsampledDepth, downsampledNormal, tileMask, packedPixel, historyCoord;
        public RenderTexture samples, sampleRays, diffuse, specular, confidence, filteredDiffuse, filteredSpecular;
        public readonly RenderTexture[] depthHistory = new RenderTexture[2];
        public readonly RenderTexture[] diffuseHistory = new RenderTexture[2];
        public readonly RenderTexture[] specularHistory = new RenderTexture[2];
        public readonly RenderTexture[] moments = new RenderTexture[2];
        public readonly RenderTexture[] frameCount = new RenderTexture[2];
        public RenderTexture historyConfidence;

        public GraphicsBuffer constants, cells, coarseCells, traceList, traceCounter, traceArgs;
        public GraphicsBuffer visibleHash, hiddenHash;
        public readonly GraphicsBuffer[] visibleHashFiltered = new GraphicsBuffer[2];
        public readonly GraphicsBuffer[] hiddenHashFiltered = new GraphicsBuffer[2];
        public bool cleared;

        public const int CoarseBlock = 4;
        public const int CoarseMaxLights = 1024;

        public bool Matches(in AgesManyLightGpuConstants c) =>
            viewSize.x == (int)c.viewSize.x && viewSize.y == (int)c.viewSize.y &&
            downsampledSize.x == (int)c.downsampledSize.x && downsampledSize.y == (int)c.downsampledSize.y &&
            sampleSize.x == (int)c.downsampledSize.x * c.sampleLayout.z &&
            sampleSize.y == (int)c.downsampledSize.y * c.sampleLayout.w &&
            grid.x == c.grid.x && grid.y == c.grid.y && grid.z == c.grid.z && cellWords == c.grid.w;

        public AgesManyLightResources(in AgesManyLightGpuConstants c)
        {
            viewSize = new Vector2Int((int)c.viewSize.x, (int)c.viewSize.y);
            downsampledSize = new Vector2Int((int)c.downsampledSize.x, (int)c.downsampledSize.y);
            sampleSize = new Vector2Int(downsampledSize.x * c.sampleLayout.z, downsampledSize.y * c.sampleLayout.w);
            tiles = new Vector2Int((viewSize.x + 7) / 8, (viewSize.y + 7) / 8);
            grid = new Vector3Int(c.grid.x, c.grid.y, c.grid.z);
            cellWords = c.grid.w;
            coarseGrid = new Vector3Int((grid.x + CoarseBlock - 1) / CoarseBlock, (grid.y + CoarseBlock - 1) / CoarseBlock,
                                        (grid.z + CoarseBlock - 1) / CoarseBlock);
            coarseCellWords = 1 + CoarseMaxLights;

            downsampledDepth = Texture(downsampledSize, GraphicsFormat.R32_SFloat, "_AgesMLDownsampledDepth");
            downsampledNormal = Texture(downsampledSize, GraphicsFormat.R8G8B8A8_UNorm, "_AgesMLDownsampledNormal");
            tileMask = Texture(tiles, GraphicsFormat.R32_UInt, "_AgesMLTileMask");
            packedPixel = Texture(viewSize, GraphicsFormat.R8_UInt, "_AgesMLPackedPixel");
            historyCoord = Texture(viewSize, GraphicsFormat.R16G16_UInt, "_AgesMLHistoryCoord");
            samples = Texture(sampleSize, GraphicsFormat.R32_UInt, "_AgesMLSamples");
            sampleRays = Texture(sampleSize, GraphicsFormat.R32_UInt, "_AgesMLSampleRays");
            diffuse = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLDiffuse");
            specular = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLSpecular");
            confidence = Texture(viewSize, GraphicsFormat.R8_UNorm, "_AgesMLConfidence");
            filteredDiffuse = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLFilteredDiffuse");
            filteredSpecular = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLFilteredSpecular");
            historyConfidence = Texture(viewSize, GraphicsFormat.R8G8_UNorm, "_AgesMLHistoryConfidence");
            for (int i = 0; i < 2; i++)
            {
                depthHistory[i] = Texture(viewSize, GraphicsFormat.R32_SFloat, "_AgesMLDepthHistory");
                diffuseHistory[i] = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLDiffuseHistory");
                specularHistory[i] = Texture(viewSize, GraphicsFormat.B10G11R11_UFloatPack32, "_AgesMLSpecularHistory");
                moments[i] = Texture(viewSize, GraphicsFormat.R16G16B16A16_SFloat, "_AgesMLMoments");
                frameCount[i] = Texture(viewSize, GraphicsFormat.R8_UInt, "_AgesMLFrameCount");
            }

            constants = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, AgesManyLightGpuConstants.Size);
            cells = Words(grid.x * grid.y * grid.z * cellWords);
            coarseCells = Words(coarseGrid.x * coarseGrid.y * coarseGrid.z * coarseCellWords);
            traceList = Words(sampleSize.x * sampleSize.y);
            traceCounter = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 1, 4);
            traceArgs = new GraphicsBuffer(GraphicsBuffer.Target.Raw | GraphicsBuffer.Target.IndirectArguments, 4, 4);
            int hashTiles = tiles.x * tiles.y;
            visibleHash = Words(hashTiles * 4);
            hiddenHash = Words(hashTiles * 2);
            for (int i = 0; i < 2; i++)
            {
                visibleHashFiltered[i] = Words(hashTiles * 4);
                hiddenHashFiltered[i] = Words(hashTiles * 2);
            }
        }

        /// <summary>Bytes of the textures and buffers this camera holds.</summary>
        public long Bytes
        {
            get
            {
                long pixels = (long)viewSize.x * viewSize.y;
                long samplePixels = (long)sampleSize.x * sampleSize.y;
                long downsampled = (long)downsampledSize.x * downsampledSize.y;
                // Per pixel: packed 1, coord 4, lighting 4 x 4, confidence 3, histories 2 x (4+4+4+8+1).
                long textures = pixels * (1 + 4 + 16 + 3 + 42) + samplePixels * 8 + downsampled * 8;
                long buffers = 4L * (cells.count + coarseCells.count + traceList.count + 3L * (visibleHash.count + hiddenHash.count));
                return textures + buffers;
            }
        }

        /// <summary>The previous-frame hashes must read as empty when there is no history.</summary>
        public void ClearHashes()
        {
            for (int i = 0; i < 2; i++)
            {
                visibleHashFiltered[i].SetData(new uint[visibleHashFiltered[i].count]);
                hiddenHashFiltered[i].SetData(new uint[hiddenHashFiltered[i].count]);
            }
            cleared = true;
        }

        static GraphicsBuffer Words(int count) => new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.Max(count, 1), 4);

        static RenderTexture Texture(Vector2Int size, GraphicsFormat format, string name)
        {
            var t = new RenderTexture(new RenderTextureDescriptor(size.x, size.y, format, GraphicsFormat.None)
            {
                enableRandomWrite = true,
            })
            {
                name = name,
                filterMode = FilterMode.Point,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        public void Dispose()
        {
            foreach (var t in new[] { downsampledDepth, downsampledNormal, tileMask, packedPixel, historyCoord, samples,
                                      sampleRays, diffuse, specular, confidence, filteredDiffuse, filteredSpecular,
                                      historyConfidence, depthHistory[0], depthHistory[1], diffuseHistory[0],
                                      diffuseHistory[1], specularHistory[0], specularHistory[1], moments[0], moments[1],
                                      frameCount[0], frameCount[1] })
                if (t != null) { t.Release(); CoreUtilsDestroy(t); }
            foreach (var b in new[] { constants, cells, coarseCells, traceList, traceCounter, traceArgs, visibleHash,
                                      hiddenHash, visibleHashFiltered[0], visibleHashFiltered[1], hiddenHashFiltered[0],
                                      hiddenHashFiltered[1] })
                b?.Release();
        }

        static void CoreUtilsDestroy(UnityEngine.Object o) => UnityEngine.Rendering.CoreUtils.Destroy(o);
    }
}
