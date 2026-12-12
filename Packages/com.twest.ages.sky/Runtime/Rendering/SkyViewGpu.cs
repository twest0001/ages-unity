// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky.Components;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Sky.Rendering
{
    /// <summary>The GPU side of one sky view: LUTs, volumes, histories and the constant buffer.</summary>
    internal sealed unsafe class SkyViewGpu : IDisposable
    {
        public readonly GraphicsBuffer Constants =
            new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesSkyGpuConstants));
        public readonly GraphicsBuffer FogInstances =
            new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)AgesSkyH.AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, sizeof(AgesSkyGpuFogVolume));
        public readonly GraphicsBuffer DistantSkyLight = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, 16);
        public readonly GraphicsBuffer DrawArgs =
            new GraphicsBuffer(GraphicsBuffer.Target.Raw | GraphicsBuffer.Target.IndirectArguments, 4, 4);
        public GraphicsBuffer TileList;

        public RenderTexture Transmittance, MultiScattering, ViewLut, ApVolume;
        public RenderTexture FogVBufferA, FogVBufferB, FogVolume, LocalFogTiles;
        public readonly RenderTexture[] FogScattering = new RenderTexture[2];
        public readonly RenderTexture[] ConservativeDepth = new RenderTexture[2];
        public RenderTexture Translucency;
        public SkyViewClouds Clouds;

        /// <summary>Which of the two history targets this frame writes.</summary>
        public int Current;
        /// <summary>Dirty bits not yet acted on (a view can be built without being drawn).</summary>
        public uint PendingDirty;

        AgesSkyResourceSizes _sizes;
        bool _allocated;

        public static GraphicsFormat Format(uint format) => format switch
        {
            1u => GraphicsFormat.R32G32B32A32_SFloat,
            2u => GraphicsFormat.R8G8B8A8_UNorm,
            _ => GraphicsFormat.R16G16B16A16_SFloat,
        };

        /// <summary>Allocates or reallocates for the sizes the library asked for. True when anything was recreated.</summary>
        public bool Ensure(in AgesSkyResourceSizes sizes)
        {
            var copy = sizes;
            if (_allocated && UnsafeUtility.MemCmp(UnsafeUtility.AddressOf(ref copy), UnsafeUtility.AddressOf(ref _sizes), sizeof(AgesSkyResourceSizes)) == 0)
                return false;
            _sizes = copy;
            _allocated = true;

            var lut = Format(copy.lut_format);
            Target2D(ref Transmittance, copy.transmittance_lut[0], copy.transmittance_lut[1], Format(copy.transmittance_format), "AgesSkyTransmittanceLut");
            Target2D(ref MultiScattering, copy.multi_scattering_lut[0], copy.multi_scattering_lut[1], lut, "AgesSkyMultiScatteringLut");
            Target2D(ref ViewLut, copy.sky_view_lut[0], copy.sky_view_lut[1], lut, "AgesSkyViewLut");
            Target3D(ref ApVolume, copy.ap_volume[0], copy.ap_volume[1], copy.ap_volume[2], lut, "AgesSkyApVolume");

            uint fx = copy.fog_grid_resource[0], fy = copy.fog_grid_resource[1], fz = copy.fog_grid_resource[2];
            var half = GraphicsFormat.R16G16B16A16_SFloat;
            Target3D(ref FogVBufferA, fx, fy, fz, half, "AgesSkyFogVBufferA");
            Target3D(ref FogVBufferB, fx, fy, fz, half, "AgesSkyFogVBufferB");
            Target3D(ref FogVolume, fx, fy, fz, half, "AgesSkyFogVolume");
            for (int i = 0; i < 2; i++)
            {
                Target3D(ref FogScattering[i], fx, fy, fz, half, "AgesSkyFogLightScattering" + i);
                Target2D(ref ConservativeDepth[i], fx, fy, GraphicsFormat.R32_SFloat, "AgesSkyFogConservativeDepth" + i);
            }

            uint tx = Math.Max(copy.local_fog_tiles[0], 1u), ty = Math.Max(copy.local_fog_tiles[1], 1u),
                 slices = Math.Max(copy.local_fog_tiles[2], 2u);
            Release(ref LocalFogTiles);
            LocalFogTiles = Create(new RenderTextureDescriptor((int)tx, (int)ty)
            {
                graphicsFormat = GraphicsFormat.R32_UInt,
                dimension = TextureDimension.Tex2DArray,
                volumeDepth = (int)slices,
            }, "AgesSkyLocalFogTiles", FilterMode.Point);
            TileList?.Dispose();
            TileList = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)(tx * ty), 4);
            return true;
        }

        static RenderTexture Create(RenderTextureDescriptor d, string name, FilterMode filter)
        {
            d.enableRandomWrite = true;
            d.msaaSamples = 1;
            var t = new RenderTexture(d)
            {
                name = name,
                filterMode = filter,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        static void Target2D(ref RenderTexture t, uint w, uint h, GraphicsFormat format, string name)
        {
            Release(ref t);
            t = Create(new RenderTextureDescriptor((int)Math.Max(w, 1u), (int)Math.Max(h, 1u)) { graphicsFormat = format },
                       name, format == GraphicsFormat.R32_SFloat ? FilterMode.Point : FilterMode.Bilinear);
        }

        static void Target3D(ref RenderTexture t, uint w, uint h, uint d, GraphicsFormat format, string name)
        {
            Release(ref t);
            t = Create(new RenderTextureDescriptor((int)Math.Max(w, 1u), (int)Math.Max(h, 1u))
            {
                graphicsFormat = format,
                dimension = TextureDimension.Tex3D,
                volumeDepth = (int)Math.Max(d, 1u),
            }, name, FilterMode.Bilinear);
        }

        internal static void Release(ref RenderTexture t)
        {
            if (t == null) return;
            t.Release();
            if (Application.isPlaying) UnityEngine.Object.Destroy(t);
            else UnityEngine.Object.DestroyImmediate(t);
            t = null;
        }

        public void EnsureTranslucency(Vector3Int size)
        {
            if (Translucency != null && Translucency.width == size.x && Translucency.height == size.y && Translucency.volumeDepth == size.z)
                return;
            Target3D(ref Translucency, (uint)size.x, (uint)size.y, (uint)size.z, GraphicsFormat.R16G16B16A16_SFloat, "AgesSkyTranslucencyFog");
        }

        public void Dispose()
        {
            Constants.Dispose();
            FogInstances.Dispose();
            DistantSkyLight.Dispose();
            DrawArgs.Dispose();
            TileList?.Dispose();
            Release(ref Transmittance);
            Release(ref MultiScattering);
            Release(ref ViewLut);
            Release(ref ApVolume);
            Release(ref FogVBufferA);
            Release(ref FogVBufferB);
            Release(ref FogVolume);
            Release(ref LocalFogTiles);
            Release(ref Translucency);
            Clouds?.Dispose();
            for (int i = 0; i < 2; i++)
            {
                Release(ref FogScattering[i]);
                Release(ref ConservativeDepth[i]);
            }
        }
    }
}
