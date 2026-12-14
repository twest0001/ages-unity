// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Rendering
{
    /// <summary>
    /// Binds every sky resource by its HLSL name. Unity binds only what a kernel or
    /// pass declares, so one list serves all of them.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed class SkyBindings
    {
        public static readonly int Constants = Shader.PropertyToID("AgesSkyConstants");
        static readonly int
            Transmittance = Shader.PropertyToID("AgesSkyTransmittanceLut"),
            MultiScattering = Shader.PropertyToID("AgesSkyMultiScatteringLut"),
            ViewLut = Shader.PropertyToID("AgesSkyViewLut"),
            ApVolume = Shader.PropertyToID("AgesSkyApVolume"),
            DistantSkyLight = Shader.PropertyToID("AgesSkyDistantSkyLight"),
            FogVolume = Shader.PropertyToID("AgesSkyFogVolume"),
            CloudShadow0 = Shader.PropertyToID("AgesSkyCloudShadow0"),
            CloudShadow1 = Shader.PropertyToID("AgesSkyCloudShadow1"),
            CloudSkyAo = Shader.PropertyToID("AgesSkyCloudSkyAo"),
            BlueNoise = Shader.PropertyToID("AgesSkyBlueNoise"),
            FogCubemap = Shader.PropertyToID("AgesSkyFogInscatteringCubemap"),
            SceneDepth = Shader.PropertyToID("AgesSkySceneDepth"),
            VBufferA = Shader.PropertyToID("AgesSkyFogVBufferA"),
            VBufferB = Shader.PropertyToID("AgesSkyFogVBufferB"),
            Scattering = Shader.PropertyToID("AgesSkyFogLightScattering"),
            ScatteringHistory = Shader.PropertyToID("AgesSkyFogLightScatteringHistory"),
            ConservativeDepth = Shader.PropertyToID("AgesSkyFogConservativeDepth"),
            PrevConservativeDepth = Shader.PropertyToID("AgesSkyFogPrevConservativeDepth"),
            LocalInstances = Shader.PropertyToID("AgesSkyLocalFogInstances"),
            LocalTiles = Shader.PropertyToID("AgesSkyLocalFogTiles"),
            LocalTileList = Shader.PropertyToID("AgesSkyLocalFogTileList"),
            TransmittanceUav = Shader.PropertyToID("AgesSkyTransmittanceLutUav"),
            MultiScatteringUav = Shader.PropertyToID("AgesSkyMultiScatteringLutUav"),
            ViewLutUav = Shader.PropertyToID("AgesSkyViewLutUav"),
            ApVolumeUav = Shader.PropertyToID("AgesSkyApVolumeUav"),
            DistantSkyLightUav = Shader.PropertyToID("AgesSkyDistantSkyLightUav"),
            VBufferAUav = Shader.PropertyToID("AgesSkyFogVBufferAUav"),
            VBufferBUav = Shader.PropertyToID("AgesSkyFogVBufferBUav"),
            ScatteringUav = Shader.PropertyToID("AgesSkyFogLightScatteringUav"),
            FogVolumeUav = Shader.PropertyToID("AgesSkyFogVolumeUav"),
            ConservativeDepthUav = Shader.PropertyToID("AgesSkyFogConservativeDepthUav"),
            LocalTilesUav = Shader.PropertyToID("AgesSkyLocalFogTilesUav"),
            LocalTileListUav = Shader.PropertyToID("AgesSkyLocalFogTileListUav"),
            LocalDrawArgsUav = Shader.PropertyToID("AgesSkyLocalFogDrawArgsUav"),
            ShapeNoise = Shader.PropertyToID("AgesSkyCloudShapeNoise"),
            DetailNoise = Shader.PropertyToID("AgesSkyCloudDetailNoise"),
            CoverageMap = Shader.PropertyToID("AgesSkyCloudCoverageMap"),
            SkyLightR = Shader.PropertyToID("AgesSkyUnitySkyLightR"),
            SkyLightG = Shader.PropertyToID("AgesSkyUnitySkyLightG"),
            SkyLightB = Shader.PropertyToID("AgesSkyUnitySkyLightB"),
            FogBoundaryA = Shader.PropertyToID("AgesSkyFogBoundaryA"),
            FogBoundaryB = Shader.PropertyToID("AgesSkyFogBoundaryB"),
            FogBoundaryC = Shader.PropertyToID("AgesSkyFogBoundaryC"),
            FogBoundaryD = Shader.PropertyToID("AgesSkyFogBoundaryD");

        public SkyViewGpu Gpu;
        public RenderTargetIdentifier SceneDepthTexture;
        public Texture Inscattering, BlueNoiseTexture;
        public SkyCloudNoise Noise;
        public Vector4 SkyR, SkyG, SkyB;
        /// <summary>World boundary fog and cloud horizon fade, from <see cref="SkyFogBoundary.Pack"/>.</summary>
        public Vector4 BoundaryA, BoundaryB, BoundaryC, BoundaryD;

        static Texture3D s_Clear3D;
        static Cubemap s_BlackCube;

        static GraphicsBuffer s_Fallback;

        /// <summary>
        /// Binds a small zeroed buffer as the global of every sky structured buffer, so a draw that reads
        /// them before (or without) the sky passes gets zeros instead of a "none provided" warning.
        /// </summary>
        public static void BindFallbackBuffers()
        {
            if (s_Fallback == null)
            {
                s_Fallback = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 256, 16) { name = "AGES sky fallback" };
                s_Fallback.SetData(new Vector4[256]);
                Application.quitting += () => { s_Fallback?.Release(); s_Fallback = null; };
#if UNITY_EDITOR
                UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += () => { s_Fallback?.Release(); s_Fallback = null; };
#endif
            }
            Shader.SetGlobalBuffer(DistantSkyLight, s_Fallback);
            Shader.SetGlobalBuffer(LocalInstances, s_Fallback);
            Shader.SetGlobalBuffer(LocalTileList, s_Fallback);
        }

        static void EnsureDummies()
        {
            BindFallbackBuffers();
            if (s_Clear3D == null)
            {
                s_Clear3D = new Texture3D(1, 1, 1, TextureFormat.RGBAHalf, false) { hideFlags = HideFlags.HideAndDontSave };
                s_Clear3D.SetPixel(0, 0, 0, new Color(0, 0, 0, 1)); // no light, full transmittance
                s_Clear3D.Apply();
            }
            if (s_BlackCube == null)
            {
                s_BlackCube = new Cubemap(1, TextureFormat.RGBAHalf, false) { hideFlags = HideFlags.HideAndDontSave };
                for (int f = 0; f < 6; f++) s_BlackCube.SetPixel((CubemapFace)f, 0, 0, Color.black);
                s_BlackCube.Apply();
            }
        }

        public void Bind(CommandBuffer cmd, ComputeShader cs, int kernel)
        {
            EnsureDummies();
            var g = Gpu;
            int c = g.Current, p = 1 - c;
            cmd.SetComputeConstantBufferParam(cs, Constants, g.Constants, 0, g.Constants.stride);
            void T(int id, RenderTargetIdentifier t) => cmd.SetComputeTextureParam(cs, kernel, id, t);
            void B(int id, GraphicsBuffer b) => cmd.SetComputeBufferParam(cs, kernel, id, b);

            T(Transmittance, g.Transmittance);
            T(MultiScattering, g.MultiScattering);
            T(ViewLut, g.ViewLut);
            T(ApVolume, g.ApVolume);
            B(DistantSkyLight, g.DistantSkyLight);
            T(FogVolume, g.FogVolume);
            // Black is no cloud: no optical depth.
            T(CloudShadow0, g.Clouds?.Shadow0 != null ? g.Clouds.Shadow0 : Texture2D.blackTexture);
            T(CloudShadow1, g.Clouds?.Shadow1 != null ? g.Clouds.Shadow1 : Texture2D.blackTexture);
            T(CloudSkyAo, g.Clouds?.SkyOcclusion != null ? g.Clouds.SkyOcclusion : Texture2D.blackTexture);
            T(BlueNoise, BlueNoiseTexture != null ? BlueNoiseTexture : Texture2D.grayTexture);
            if (Noise?.Shape != null)
            {
                T(ShapeNoise, Noise.Shape);
                T(DetailNoise, Noise.Detail);
                T(CoverageMap, Noise.Coverage);
            }
            T(FogCubemap, Inscattering != null ? Inscattering : s_BlackCube);
            T(SceneDepth, SceneDepthTexture);
            T(VBufferA, g.FogVBufferA);
            T(VBufferB, g.FogVBufferB);
            T(Scattering, g.FogScattering[c]);
            T(ScatteringHistory, g.FogScattering[p]);
            T(ConservativeDepth, g.ConservativeDepth[c]);
            T(PrevConservativeDepth, g.ConservativeDepth[p]);
            B(LocalInstances, g.FogInstances);
            T(LocalTiles, g.LocalFogTiles);
            B(LocalTileList, g.TileList);

            T(TransmittanceUav, g.Transmittance);
            T(MultiScatteringUav, g.MultiScattering);
            T(ViewLutUav, g.ViewLut);
            T(ApVolumeUav, g.ApVolume);
            B(DistantSkyLightUav, g.DistantSkyLight);
            T(VBufferAUav, g.FogVBufferA);
            T(VBufferBUav, g.FogVBufferB);
            T(ScatteringUav, g.FogScattering[c]);
            T(FogVolumeUav, g.FogVolume);
            T(ConservativeDepthUav, g.ConservativeDepth[c]);
            T(LocalTilesUav, g.LocalFogTiles);
            B(LocalTileListUav, g.TileList);
            B(LocalDrawArgsUav, g.DrawArgs);

            cmd.SetComputeVectorParam(cs, SkyLightR, SkyR);
            cmd.SetComputeVectorParam(cs, SkyLightG, SkyG);
            cmd.SetComputeVectorParam(cs, SkyLightB, SkyB);
            cmd.SetComputeVectorParam(cs, FogBoundaryA, BoundaryA);
            cmd.SetComputeVectorParam(cs, FogBoundaryB, BoundaryB);
            cmd.SetComputeVectorParam(cs, FogBoundaryC, BoundaryC);
            cmd.SetComputeVectorParam(cs, FogBoundaryD, BoundaryD);
        }

        /// <summary>What the full-screen passes read.</summary>
        public void Fill(MaterialPropertyBlock block)
        {
            EnsureDummies();
            var g = Gpu;
            block.SetConstantBuffer(Constants, g.Constants, 0, g.Constants.stride);
            block.SetTexture(Transmittance, g.Transmittance);
            block.SetTexture(MultiScattering, g.MultiScattering);
            block.SetTexture(ViewLut, g.ViewLut);
            block.SetTexture(ApVolume, g.ApVolume);
            block.SetBuffer(DistantSkyLight, g.DistantSkyLight);
            block.SetTexture(FogVolume, g.FogVolume);
            block.SetTexture(CloudShadow0, g.Clouds?.Shadow0 != null ? g.Clouds.Shadow0 : Texture2D.blackTexture);
            block.SetTexture(CloudShadow1, g.Clouds?.Shadow1 != null ? g.Clouds.Shadow1 : Texture2D.blackTexture);
            block.SetTexture(CloudSkyAo, g.Clouds?.SkyOcclusion != null ? g.Clouds.SkyOcclusion : Texture2D.blackTexture);
            block.SetTexture(FogCubemap, Inscattering != null ? Inscattering : s_BlackCube);
            block.SetBuffer(LocalInstances, g.FogInstances);
            block.SetBuffer(LocalTileList, g.TileList);
            block.SetVector(SkyLightR, SkyR);
            block.SetVector(SkyLightG, SkyG);
            block.SetVector(SkyLightB, SkyB);
            block.SetVector(FogBoundaryA, BoundaryA);
            block.SetVector(FogBoundaryB, BoundaryB);
            block.SetVector(FogBoundaryC, BoundaryC);
            block.SetVector(FogBoundaryD, BoundaryD);
        }

        /// <summary>Resources a property block cannot hold or the frame graph owns.</summary>
        public void BindGlobals(CommandBuffer cmd)
        {
            cmd.SetGlobalTexture(SceneDepth, SceneDepthTexture);
            cmd.SetGlobalTexture(LocalTiles, Gpu.LocalFogTiles);
        }
    }
}
