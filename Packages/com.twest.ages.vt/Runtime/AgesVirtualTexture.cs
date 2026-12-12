// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Vt
{
    /// <summary>What a virtual texture stores. Values as the native material types.</summary>
    public enum AgesVtContents
    {
        BaseColor = 0,
        Mask4 = 1,
        BaseColorNormalRoughness = 2,
        WorldHeight = 6,
        Displacement = 7,
    }

    /// <summary>Authoring settings of one virtual texture (the box itself is the volume component).</summary>
    [CreateAssetMenu(menuName = "AGES/Virtual Texturing/Virtual Texture", fileName = "VirtualTexture")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.vt/Editor/Icons/AgesVtAsset.png")]
    public sealed class AgesVirtualTexture : ScriptableObject
    {
        [Tooltip("What the texture stores: base color, a 4-channel mask, color with normal and roughness, world height, or displacement.")]
        public AgesVtContents contents = AgesVtContents.BaseColorNormalRoughness;
        [Tooltip("Pages along the longer side of the volume. Rounded up to a power of two.")]
        [Range(1, 4096)] public int sizeInPages = 256;
        [Tooltip("Texels of a page without its border.")]
        [Range(64, 1024)] public int tileSize = 256;
        [Range(0, 8)] public int tileBorder = 4;
        [Tooltip("Coarsest levels to leave out. Each one multiplies the locked pages by four.")]
        [Range(0, 5)] public int removeLowMips = 0;
        [Tooltip("The atlas holds this many pages squared. Volumes with equal formats share it.")]
        [Range(2, 64)] public int poolWidthInPages = 32;
        [Tooltip("Update the texture every frame instead of only when its contents change.")]
        public bool continuousUpdate;

        /// <summary>Raised when a value changes, so that live volumes are rebuilt.</summary>
        public static event Action<AgesVirtualTexture> Changed;

        public int TexelSize => Mathf.NextPowerOfTwo(sizeInPages) * Mathf.NextPowerOfTwo(tileSize);

        void OnValidate() => Changed?.Invoke(this);

        internal AgesVtRvtSettings ToNative()
        {
            unsafe
            {
                return new AgesVtRvtSettings
                {
                    size = (uint)sizeof(AgesVtRvtSettings),
                    version = AgesVtH.AGES_VT_RVT_SETTINGS_VERSION,
                    material_type = (uint)contents,
                    size_in_pages = (uint)sizeInPages,
                    tile_size = (uint)tileSize,
                    tile_border = (uint)tileBorder,
                    compress = 0, // compressed layers need the block compression pass (M2)
                    remove_low_mips = (uint)removeLowMips,
                    pool_width_in_pages = (uint)poolWidthInPages,
                };
            }
        }
    }
}
