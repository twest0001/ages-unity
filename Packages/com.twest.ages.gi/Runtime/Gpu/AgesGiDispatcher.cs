// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. Records one camera's GI dispatches, in order, into a command
// buffer. Constants and resources are set on every shader and kernel: unused
// names are ignored, missing used ones are errors.
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Gi
{
    internal struct AgesGiLightRecord // 48 bytes, AgesGiLight in AgesGiGpu.hlsl
    {
        public Vector3 Position;
        public float Range;
        public Vector3 Color;
        public uint Type;
        public Vector3 Direction;
        public float SpotCos;
    }

    internal struct AgesGiFrameConstants
    {
        public Matrix4x4 ViewProj, ViewProjInv, PrevViewProj;
        public Vector4 Platform, ZParams, HzbInfo, CameraPosition, ScreenSize, ProbeCount;
        public Vector4 SdfInfo, CardGridOrigin, CardGridDims, SkyColor, GroundColor, LightCount;
        public Vector4 RcInfo, RcAtlas, ScreenTrace, SurfaceParams, RcTrace, Space;
    }

    internal sealed class AgesGiDispatcher
    {
        static int Id(string name) => Shader.PropertyToID(name);

        readonly ComputeShader _pyramid, _grid, _surface, _radiance, _probes, _gather, _denoise, _reflections;
        readonly ComputeShader[] _all;
        readonly Vector4[] _sdfBounds = new Vector4[4];
        readonly Texture3D _noVolume;

        public AgesGiDispatcher()
        {
            _pyramid = Resources.Load<ComputeShader>("AgesGiDepthPyramid");
            _grid = Resources.Load<ComputeShader>("AgesGiCardGrid");
            _surface = Resources.Load<ComputeShader>("AgesGiSurfaceLighting");
            _radiance = Resources.Load<ComputeShader>("AgesGiRadianceCache");
            _probes = Resources.Load<ComputeShader>("AgesGiScreenProbes");
            _gather = Resources.Load<ComputeShader>("AgesGiFinalGather");
            _denoise = Resources.Load<ComputeShader>("AgesGiDenoise");
            _reflections = Resources.Load<ComputeShader>("AgesGiReflections");
            _all = new[] { _pyramid, _grid, _surface, _radiance, _probes, _gather, _denoise, _reflections };
            _noVolume = new Texture3D(1, 1, 1, TextureFormat.RFloat, false) { hideFlags = HideFlags.HideAndDontSave };
            _noVolume.SetPixel(0, 0, 0, new Color(1e6f, 0, 0, 0));
            _noVolume.Apply();
        }

        public bool Ready
        {
            get
            {
                foreach (var cs in _all)
                    if (cs == null) return false;
                return true;
            }
        }

        public void Dispose() => CoreUtils.Destroy(_noVolume);

        void SetConstants(CommandBuffer cmd, in AgesGiFrameConstants c, AgesGiSceneData data)
        {
            for (int i = 0; i < 4; i++)
            {
                if (i >= data.DistanceFieldCount) { _sdfBounds[i] = Vector4.zero; continue; }
                var b = data.DistanceFieldBounds[i];
                Vector3 min = b.min - data.CameraPosition;
                _sdfBounds[i] = new Vector4(min.x, min.y, min.z, 1f / b.size.x);
            }
            foreach (var cs in _all)
            {
                cmd.SetComputeMatrixParam(cs, Id("_AgesGiViewProj"), c.ViewProj);
                cmd.SetComputeMatrixParam(cs, Id("_AgesGiViewProjInv"), c.ViewProjInv);
                cmd.SetComputeMatrixParam(cs, Id("_AgesGiPrevViewProj"), c.PrevViewProj);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiPlatform"), c.Platform);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiZParams"), c.ZParams);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiHzbInfo"), c.HzbInfo);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiCameraPosition"), c.CameraPosition);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiScreenSize"), c.ScreenSize);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiProbeCount"), c.ProbeCount);
                cmd.SetComputeVectorArrayParam(cs, Id("_AgesGiSdfOriginInvExtent"), _sdfBounds);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiSdfInfo"), c.SdfInfo);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiCardGridOrigin"), c.CardGridOrigin);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiCardGridDims"), c.CardGridDims);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiSkyColor"), c.SkyColor);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiGroundColor"), c.GroundColor);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiLightCount"), c.LightCount);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiRcInfo"), c.RcInfo);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiRcAtlas"), c.RcAtlas);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiScreenTraceParams"), c.ScreenTrace);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiSurfaceParams"), c.SurfaceParams);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiRcTraceParams"), c.RcTrace);
                cmd.SetComputeVectorParam(cs, Id("_AgesGiSpace"), c.Space);
            }
        }

        struct Inputs
        {
            public AgesGiResources R;
            public AgesGiSceneData Data;
            public RenderTargetIdentifier Depth, Normals;
        }

        Inputs _in;

        // Finds a kernel and binds every read-only resource to it.
        int Kernel(CommandBuffer cmd, ComputeShader cs, string name)
        {
            int k = cs.FindKernel(name);
            var r = _in.R;
            var d = _in.Data;
            void Tex(string n, RenderTargetIdentifier t) => cmd.SetComputeTextureParam(cs, k, Id(n), t);
            void Buf(string n, GraphicsBuffer b) => cmd.SetComputeBufferParam(cs, k, Id(n), b);

            Tex("_AgesGiSceneDepth", _in.Depth);
            Tex("_AgesGiSceneNormals", _in.Normals);
            for (int i = 0; i < 4; i++)
                Tex("_AgesGiSdf" + i, i < d.DistanceFieldCount ? d.DistanceFields[i] : _noVolume);
            Tex("_AgesGiCardDepth", d.CardDepth);
            Tex("_AgesGiCardAlbedo", d.CardAlbedo);
            Tex("_AgesGiCardNormal", d.CardNormal);
            Tex("_AgesGiCardEmissive", d.CardEmissive);
            Tex("_AgesGiCardRadiance", r.CardRadiance);
            Tex("_AgesGiCardDirectRead", r.CardDirect);
            Tex("_AgesGiCardIndirectRead", r.CardIndirect);
            Tex("_AgesGiRadiosityTrace", r.RadiosityTrace);
            Tex("_AgesGiRadiosityFiltered", r.RadiosityFiltered);
            Tex("_AgesGiRadiosityShR", r.RadiosityShR);
            Tex("_AgesGiRadiosityShG", r.RadiosityShG);
            Tex("_AgesGiRadiosityShB", r.RadiosityShB);
            Tex("_AgesGiRcRadianceRead", r.RcAtlas);
            Tex("_AgesGiClosestHzb", r.Hzb);
            Tex("_AgesGiHistoryColor", r.HistoryColor);
            Tex("_AgesGiProbePosition", r.ProbePosition);
            Tex("_AgesGiProbeNormal", r.ProbeNormal);

            Buf("_AgesGiCards", d.Cards);
            Buf("_AgesGiCardGrid", r.CardGrid);
            Buf("_AgesGiClipmaps", d.Clipmaps);
            Buf("_AgesGiIndirection", d.Indirection);
            Buf("_AgesGiProbes", d.Probes);
            Buf("_AgesGiProbeTraces", d.ProbeTraces);
            Buf("_AgesGiRcShRead", r.RcSh);
            Buf("_AgesGiLights", r.Lights);
            Buf("_AgesGiProbeShRead", r.ProbeSh);
            return k;
        }

        static int Groups(int size, int group = 8) => (size + group - 1) / group;

        void SurfacePass(CommandBuffer cmd, string kernel, GraphicsBuffer tiles, int count)
        {
            if (count == 0) return;
            int k = Kernel(cmd, _surface, kernel);
            cmd.SetComputeBufferParam(_surface, k, Id("_AgesGiCardTiles"), tiles);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiCardDirect"), _in.R.CardDirect);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiCardIndirect"), _in.R.CardIndirect);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiCardRadianceOut"), _in.R.CardRadiance);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiRadiosityTraceOut"), _in.R.RadiosityTrace);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiRadiosityFilteredOut"), _in.R.RadiosityFiltered);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiRadiosityShROut"), _in.R.RadiosityShR);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiRadiosityShGOut"), _in.R.RadiosityShG);
            cmd.SetComputeTextureParam(_surface, k, Id("_AgesGiRadiosityShBOut"), _in.R.RadiosityShB);
            cmd.DispatchCompute(_surface, k, Mathf.Min(count, 65535), 1, 1);
        }

        public void Record(CommandBuffer cmd, AgesGiResources r, AgesGiSceneData data, in AgesGiFrameConstants c,
                           RenderTargetIdentifier depth, RenderTargetIdentifier normals, AgesGiRenderSettings settings)
        {
            _in = new Inputs { R = r, Data = data, Depth = depth, Normals = normals };
            SetConstants(cmd, c, data);

            // Card grid.
            int k = Kernel(cmd, _grid, "AgesGiClearCardGrid");
            cmd.SetComputeBufferParam(_grid, k, Id("_AgesGiCardGridOut"), r.CardGrid);
            int side = AgesGiResources.CardGridSide;
            cmd.DispatchCompute(_grid, k, Groups(side * side * side, 64), 1, 1);
            if (data.CardCount > 0)
            {
                k = Kernel(cmd, _grid, "AgesGiBuildCardGrid");
                cmd.SetComputeBufferParam(_grid, k, Id("_AgesGiCardGridOut"), r.CardGrid);
                cmd.DispatchCompute(_grid, k, Groups(data.CardCount, 64), 1, 1);
            }

            // Surface cache lighting.
            SurfacePass(cmd, "AgesGiSurfaceReset", r.ResetTiles, data.ResetTiles.Count);
            SurfacePass(cmd, "AgesGiSurfaceDirect", r.DirectTiles, data.DirectTiles.Count);
            // Each stage over the whole list: filtering and interpolation read neighbouring tiles.
            foreach (var stage in new[] { "AgesGiRadiosityTrace", "AgesGiRadiosityFilter",
                                          "AgesGiRadiosityProjectSh", "AgesGiRadiosityIntegrate" })
                SurfacePass(cmd, stage, r.IndirectTiles, data.IndirectTiles.Count);
            SurfacePass(cmd, "AgesGiSurfaceCombine", r.DirectTiles, data.DirectTiles.Count);
            SurfacePass(cmd, "AgesGiSurfaceCombine", r.IndirectTiles, data.IndirectTiles.Count);

            // Closest depth pyramid.
            int w = r.Screen.x, h = r.Screen.y;
            for (int mip = 0; mip < r.Hzb.mipmapCount; mip++)
            {
                int mw = Mathf.Max(r.Hzb.width >> mip, 1), mh = Mathf.Max(r.Hzb.height >> mip, 1);
                k = Kernel(cmd, _pyramid, mip == 0 ? "AgesGiHzbReduceDepth" : "AgesGiHzbReduceMip");
                var source = mip == 0
                    ? new Vector4(w, h, 0, 0)
                    : new Vector4(Mathf.Max(r.Hzb.width >> (mip - 1), 1), Mathf.Max(r.Hzb.height >> (mip - 1), 1), 0, 0);
                cmd.SetComputeVectorParam(_pyramid, Id("_AgesGiHzbSourceSize"), source);
                if (mip > 0) cmd.SetComputeTextureParam(_pyramid, k, Id("_AgesGiHzbSource"), r.Hzb, mip - 1);
                cmd.SetComputeTextureParam(_pyramid, k, Id("_AgesGiHzbOutput"), r.Hzb, mip);
                cmd.DispatchCompute(_pyramid, k, Groups(mw), Groups(mh), 1);
            }

            // Radiance cache.
            if (data.ProbeTraceCount > 0)
            {
                int count = Mathf.Min(data.ProbeTraceCount, 65535);
                int res = data.ProbeResolution;
                k = Kernel(cmd, _radiance, "AgesGiRcTrace");
                cmd.SetComputeTextureParam(_radiance, k, Id("_AgesGiRcTraceOut"), r.RcTraces);
                cmd.DispatchCompute(_radiance, k, count, Groups(res), Groups(res));
                k = Kernel(cmd, _radiance, "AgesGiRcFilter");
                cmd.SetComputeTextureParam(_radiance, k, Id("_AgesGiRcTraceRead"), r.RcTraces);
                cmd.SetComputeBufferParam(_radiance, k, Id("_AgesGiRcRays"), r.RcRays);
                cmd.DispatchCompute(_radiance, k, count, Groups(res), Groups(res));
                k = Kernel(cmd, _radiance, "AgesGiRcResolve");
                cmd.SetComputeBufferParam(_radiance, k, Id("_AgesGiRcRays"), r.RcRays);
                cmd.SetComputeTextureParam(_radiance, k, Id("_AgesGiRcRadiance"), r.RcAtlas);
                cmd.DispatchCompute(_radiance, k, count, Groups(res + 2), Groups(res + 2));
                k = Kernel(cmd, _radiance, "AgesGiRcProject");
                cmd.SetComputeTextureParam(_radiance, k, Id("_AgesGiRcRadiance"), r.RcAtlas);
                cmd.SetComputeBufferParam(_radiance, k, Id("_AgesGiRcSh"), r.RcSh);
                cmd.DispatchCompute(_radiance, k, count, 1, 1);
            }

            // Screen probes.
            int px = r.Probes.x, py = r.Probes.y;
            k = Kernel(cmd, _probes, "AgesGiPlaceScreenProbes");
            cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbePositionOut"), r.ProbePosition);
            cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbeNormalOut"), r.ProbeNormal);
            cmd.DispatchCompute(_probes, k, Groups(px), Groups(py), 1);
            k = Kernel(cmd, _probes, "AgesGiTraceScreenProbes");
            cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbeRadianceOut"), r.ProbeRadiance);
            cmd.DispatchCompute(_probes, k, px, py, 1);
            // Three filter passes; the last one writes ProbeFiltered.
            for (int pass = 0; pass < 3; pass++)
            {
                k = Kernel(cmd, _probes, "AgesGiFilterScreenProbes");
                cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbeRadiance"), pass == 1 ? r.ProbeFiltered : r.ProbeRadiance);
                cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbeRadianceOut"), pass == 1 ? r.ProbeRadiance : r.ProbeFiltered);
                cmd.DispatchCompute(_probes, k, px, py, 1);
            }
            k = Kernel(cmd, _probes, "AgesGiProjectScreenProbes");
            cmd.SetComputeTextureParam(_probes, k, Id("_AgesGiProbeRadiance"), r.ProbeFiltered);
            cmd.SetComputeBufferParam(_probes, k, Id("_AgesGiProbeSh"), r.ProbeSh);
            cmd.DispatchCompute(_probes, k, Groups(px), Groups(py), 1);

            // Final gather.
            k = Kernel(cmd, _gather, "AgesGiIntegrate");
            cmd.SetComputeTextureParam(_gather, k, Id("_AgesGiIrradianceOut"), r.Raw);
            cmd.DispatchCompute(_gather, k, Groups(w), Groups(h), 1);

            // Denoise.
            int current = r.Current, previous = current ^ 1;
            cmd.SetComputeVectorParam(_denoise, Id("_AgesGiDenoiseParams"),
                                      new Vector4(settings.screenHistory, 1, r.HistoryValid ? 1 : 0, 0));
            k = Kernel(cmd, _denoise, "AgesGiTemporal");
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseInput"), r.Raw);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistory"), r.History[previous]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistoryLength"), r.HistoryLength[previous]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseOutput"), r.History[current]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistoryLengthOut"), r.HistoryLength[current]);
            cmd.DispatchCompute(_denoise, k, Groups(w), Groups(h), 1);
            for (int step = 1; step <= 2; step++)
            {
                cmd.SetComputeVectorParam(_denoise, Id("_AgesGiDenoiseParams"),
                                          new Vector4(settings.screenHistory, step, 1, 0));
                k = Kernel(cmd, _denoise, "AgesGiSpatial");
                cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseInput"), step == 1 ? r.History[current] : r.Scratch);
                cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseOutput"), step == 1 ? r.Scratch : r.Irradiance);
                cmd.DispatchCompute(_denoise, k, Groups(w), Groups(h), 1);
            }

            if (settings.reflections) Reflections(cmd, r, settings, current, previous);
        }

        void Reflections(CommandBuffer cmd, AgesGiResources r, AgesGiRenderSettings settings, int current, int previous)
        {
            int w = r.Screen.x, h = r.Screen.y;
            cmd.SetComputeVectorParam(_reflections, Id("_AgesGiReflectionParams"),
                                      new Vector4(settings.reflectionMaxRoughness, settings.probeRayDistance, 0, 0));
            int k = Kernel(cmd, _reflections, "AgesGiTraceReflections");
            cmd.SetComputeTextureParam(_reflections, k, Id("_AgesGiDiffuse"), r.Irradiance);
            cmd.SetComputeTextureParam(_reflections, k, Id("_AgesGiReflectionOut"), r.ReflectionRaw);
            cmd.DispatchCompute(_reflections, k, Groups(w), Groups(h), 1);

            cmd.SetComputeVectorParam(_denoise, Id("_AgesGiDenoiseParams"),
                                      new Vector4(settings.reflectionHistory, 1, r.ReflectionValid ? 1 : 0, 0));
            k = Kernel(cmd, _denoise, "AgesGiTemporal");
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseInput"), r.ReflectionRaw);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistory"), r.Reflection[previous]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistoryLength"), r.ReflectionLength[previous]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiDenoiseOutput"), r.Reflection[current]);
            cmd.SetComputeTextureParam(_denoise, k, Id("_AgesGiHistoryLengthOut"), r.ReflectionLength[current]);
            cmd.DispatchCompute(_denoise, k, Groups(w), Groups(h), 1);
        }
    }
}
