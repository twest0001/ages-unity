// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// The base, normal and mask texture arrays that converted objects read their slices from (VGMaterial.baseMapSlice and
    /// friends). Built by Use VG from the objects' URP Lit materials; the renderer feature binds it every frame.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Virtual Geometry/Texture Set", fileName = "VG Texture Set")]
    public sealed class VGTextureSet : ScriptableObject
    {
        [Tooltip("Side length of every slice, in pixels.")]
        public int size = 1024;
        [Tooltip("sRGB albedo slices, alpha kept.")]
        public Texture2DArray baseMaps;
        [Tooltip("Tangent-space normal map slices.")]
        public Texture2DArray normalMaps;
        [Tooltip("Mask slices: R metallic, G occlusion, A smoothness.")]
        public Texture2DArray maskMaps;
        [Tooltip("Source texture of each base slice (asset GUID).")]
        public string[] baseKeys = System.Array.Empty<string>();
        [Tooltip("Source texture of each normal slice (asset GUID).")]
        public string[] normalKeys = System.Array.Empty<string>();
        [Tooltip("Source textures of each mask slice (metallic GUID | occlusion GUID).")]
        public string[] maskKeys = System.Array.Empty<string>();

        /// <summary>Makes these arrays the ones the rasteriser and resolve read.</summary>
        public void Bind()
        {
            Raster.VGGpuRaster.BaseMaps = baseMaps;
            Raster.VGGpuRaster.NormalMaps = normalMaps;
            Raster.VGGpuRaster.MaskMaps = maskMaps;
        }
    }
}
