// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. The persistent GPU resources of one camera.
using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Gi
{
    internal sealed class AgesGiResources : IDisposable
    {
        public const int CardGridSide = 32;
        public const int CardsPerCell = 15;
        public const int MaxLights = 64;

        // surface cache
        public RenderTexture CardDirect, CardIndirect, CardRadiance;
        // Indirect lighting probes: traces laid out like the card atlas, SH at a quarter of it.
        public RenderTexture RadiosityTrace, RadiosityFiltered, RadiosityShR, RadiosityShG, RadiosityShB;
        public GraphicsBuffer CardGrid, ResetTiles, DirectTiles, IndirectTiles, Lights;
        // radiance cache
        public RenderTexture RcAtlas, RcTraces;
        public GraphicsBuffer RcSh, RcRays;
        // screen
        public RenderTexture Hzb, ProbePosition, ProbeNormal, ProbeRadiance, ProbeFiltered;
        public GraphicsBuffer ProbeSh;
        public RenderTexture HistoryColor, Raw, Scratch, Irradiance;
        public readonly RenderTexture[] History = new RenderTexture[2];
        public readonly RenderTexture[] HistoryLength = new RenderTexture[2];
        public RTHandle HistoryColorHandle, IrradianceHandle;
        // reflections, allocated once they are switched on
        public RenderTexture ReflectionRaw;
        public readonly RenderTexture[] Reflection = new RenderTexture[2];
        public readonly RenderTexture[] ReflectionLength = new RenderTexture[2];
        public RTHandle[] ReflectionHandles = new RTHandle[2];
        public bool ReflectionValid;

        public Matrix4x4 PreviousViewProj; // world space
        public Vector2Int Screen, Probes;
        public int ProbesPerRow;
        public int Current;
        public bool HistoryValid;

        static RenderTexture Create(int width, int height, GraphicsFormat format, string name, bool mips = false)
        {
            var t = new RenderTexture(width, height, 0, format)
            {
                name = name,
                enableRandomWrite = true,
                useMipMap = mips,
                autoGenerateMips = false,
                filterMode = FilterMode.Point,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        static void Fit(ref RenderTexture t, int width, int height, GraphicsFormat format, string name, ref bool changed, bool mips = false)
        {
            if (t != null && t.width == width && t.height == height) return;
            Release(ref t);
            t = Create(width, height, format, name, mips);
            changed = true;
        }

        public static void Fit(ref GraphicsBuffer b, int count, int stride, ref bool changed)
        {
            if (b != null && b.count >= count) return;
            b?.Release();
            b = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.NextPowerOfTwo(Mathf.Max(count, 1)), stride);
            changed = true;
        }

        /// <summary>Allocates what the screen and the frame need. Returns which contents are new.</summary>
        public void Prepare(int width, int height, AgesGiSceneData data, bool reflections, out bool newAtlas, out bool newProbes)
        {
            const GraphicsFormat color = GraphicsFormat.R16G16B16A16_SFloat;
            newAtlas = newProbes = false;
            bool unused = false;
            Fit(ref CardDirect, data.AtlasWidth, data.AtlasHeight, color, "AgesGiCardDirect", ref newAtlas);
            Fit(ref CardIndirect, data.AtlasWidth, data.AtlasHeight, color, "AgesGiCardIndirect", ref newAtlas);
            Fit(ref CardRadiance, data.AtlasWidth, data.AtlasHeight, color, "AgesGiCardRadiance", ref newAtlas);
            Fit(ref RadiosityTrace, data.AtlasWidth, data.AtlasHeight, color, "AgesGiRadiosityTrace", ref newAtlas);
            Fit(ref RadiosityFiltered, data.AtlasWidth, data.AtlasHeight, color, "AgesGiRadiosityFiltered", ref newAtlas);
            int probesX = (data.AtlasWidth + 3) / 4, probesY = (data.AtlasHeight + 3) / 4;
            Fit(ref RadiosityShR, probesX, probesY, color, "AgesGiRadiosityShR", ref newAtlas);
            Fit(ref RadiosityShG, probesX, probesY, color, "AgesGiRadiosityShG", ref newAtlas);
            Fit(ref RadiosityShB, probesX, probesY, color, "AgesGiRadiosityShB", ref newAtlas);
            Fit(ref CardGrid, CardGridSide * CardGridSide * CardGridSide * (CardsPerCell + 1), 4, ref unused);
            Fit(ref ResetTiles, data.ResetTiles.Count, 4, ref unused);
            Fit(ref DirectTiles, data.DirectTiles.Count, 4, ref unused);
            Fit(ref IndirectTiles, data.IndirectTiles.Count, 4, ref unused);
            Fit(ref Lights, MaxLights, 48, ref unused);

            int tile = data.ProbeResolution + 2;
            ProbesPerRow = Mathf.Max(1, Mathf.Min(Mathf.CeilToInt(Mathf.Sqrt(data.MaxProbes)), SystemInfo.maxTextureSize / tile));
            int rows = (data.MaxProbes + ProbesPerRow - 1) / ProbesPerRow;
            Fit(ref RcAtlas, ProbesPerRow * tile, rows * tile, color, "AgesGiRadianceCache", ref newProbes);
            Fit(ref RcTraces, ProbesPerRow * tile, rows * tile, color, "AgesGiRadianceTraces", ref newProbes);
            Fit(ref RcSh, data.MaxProbes * 7, 16, ref newProbes);
            Fit(ref RcRays, data.ProbeTraceCount * data.ProbeResolution * data.ProbeResolution, 16, ref unused);

            var screen = new Vector2Int(width, height);
            if (screen != Screen) HistoryValid = false;
            Screen = screen;
            Probes = new Vector2Int((width + 15) / 16, (height + 15) / 16);
            Fit(ref Hzb, Mathf.Max(Mathf.NextPowerOfTwo(width) / 2, 1), Mathf.Max(Mathf.NextPowerOfTwo(height) / 2, 1),
                GraphicsFormat.R32_SFloat, "AgesGiClosestDepth", ref unused, true);
            Fit(ref ProbePosition, Probes.x, Probes.y, GraphicsFormat.R32G32B32A32_SFloat, "AgesGiProbePosition", ref unused);
            Fit(ref ProbeNormal, Probes.x, Probes.y, color, "AgesGiProbeNormal", ref unused);
            Fit(ref ProbeRadiance, Probes.x * 8, Probes.y * 8, color, "AgesGiProbeRadiance", ref unused);
            Fit(ref ProbeFiltered, Probes.x * 8, Probes.y * 8, color, "AgesGiProbeFiltered", ref unused);
            Fit(ref ProbeSh, Probes.x * Probes.y * 7, 16, ref unused);
            Fit(ref HistoryColor, width, height, color, "AgesGiHistoryColor", ref unused);
            Fit(ref Raw, width, height, color, "AgesGiRawIrradiance", ref unused);
            Fit(ref Scratch, width, height, color, "AgesGiScratch", ref unused);
            Fit(ref Irradiance, width, height, color, "AgesGiIrradiance", ref unused);
            for (int i = 0; i < 2; i++)
            {
                Fit(ref History[i], width, height, color, "AgesGiHistory", ref unused);
                Fit(ref HistoryLength[i], width, height, GraphicsFormat.R16_SFloat, "AgesGiHistoryLength", ref unused);
            }
            if (!reflections)
                ReflectionValid = false;
            else
            {
                bool fresh = false;
                Fit(ref ReflectionRaw, width, height, color, "AgesGiReflectionRaw", ref unused);
                for (int i = 0; i < 2; i++)
                {
                    Fit(ref Reflection[i], width, height, color, "AgesGiReflection", ref fresh);
                    Fit(ref ReflectionLength[i], width, height, GraphicsFormat.R16_SFloat, "AgesGiReflectionLength", ref fresh);
                    if (ReflectionHandles[i] == null || ReflectionHandles[i].rt != Reflection[i])
                    {
                        ReflectionHandles[i]?.Release();
                        ReflectionHandles[i] = RTHandles.Alloc(Reflection[i]);
                    }
                }
                if (fresh) ReflectionValid = false;
            }
            if (HistoryColorHandle == null || HistoryColorHandle.rt != HistoryColor)
            {
                HistoryColorHandle?.Release();
                HistoryColorHandle = RTHandles.Alloc(HistoryColor);
            }
            if (IrradianceHandle == null || IrradianceHandle.rt != Irradiance)
            {
                IrradianceHandle?.Release();
                IrradianceHandle = RTHandles.Alloc(Irradiance);
            }
        }

        static void Release(ref RenderTexture t)
        {
            if (t == null) return;
            t.Release();
            CoreUtils.Destroy(t);
            t = null;
        }

        public void Dispose()
        {
            HistoryColorHandle?.Release();
            IrradianceHandle?.Release();
            Release(ref CardDirect); Release(ref CardIndirect); Release(ref CardRadiance); Release(ref RcAtlas); Release(ref RcTraces);
            Release(ref RadiosityTrace); Release(ref RadiosityFiltered);
            Release(ref RadiosityShR); Release(ref RadiosityShG); Release(ref RadiosityShB);
            Release(ref Hzb); Release(ref ProbePosition); Release(ref ProbeNormal); Release(ref ProbeRadiance);
            Release(ref ProbeFiltered); Release(ref HistoryColor); Release(ref Raw); Release(ref Scratch);
            Release(ref Irradiance);
            Release(ref ReflectionRaw);
            for (int i = 0; i < 2; i++)
            {
                Release(ref History[i]); Release(ref HistoryLength[i]);
                ReflectionHandles[i]?.Release();
                Release(ref Reflection[i]); Release(ref ReflectionLength[i]);
            }
            CardGrid?.Release(); ResetTiles?.Release(); DirectTiles?.Release(); IndirectTiles?.Release();
            Lights?.Release(); RcSh?.Release(); RcRays?.Release(); ProbeSh?.Release();
        }
    }
}
