// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vt
{
    /// <summary>How much work virtual texturing may do per frame. The defaults are the library's.</summary>
    [CreateAssetMenu(menuName = "AGES/Virtual Texturing/Virtual Texture Quality", fileName = "VirtualTextureQuality")]
    [Ages.EditorKit.AgesDefaultAsset("Virtual Textures")]
    [UnityEngine.Icon("Packages/com.twest.ages.vt/Editor/Icons/AgesVtAsset.png")]
    public sealed class AgesVirtualTextureQuality : ScriptableObject
    {
        [Header("Budgets (game / edit mode)")]
        [Tooltip("Page loads taken from the feedback per frame.")]
        [Min(0)] public int maxUploadsPerFrame = 2;
        [Min(0)] public int maxUploadsPerFrameInEditor = 32;
        [Tooltip("Pages rendered per frame, locked and invalidated ones included. The renderer draws at most 64 in game and 512 in edit mode.")]
        [Min(0)] public int maxPagesPerFrame = 32;
        [Min(0)] public int maxPagesPerFrameInEditor = 500;
        [Min(0)] public int maxContinuousUpdates = 1;
        [Min(0)] public int maxContinuousUpdatesInEditor = 8;

        [Header("Residency")]
        [Tooltip("Frames a page must go unused before its slot may be reused.")]
        [Min(0)] public int pageFreeThreshold = 15;
        [Tooltip("Use coarser mips while an atlas holds more than it can.")]
        public bool residencyMipBias = true;
        [Range(0, 12)] public float maxResidencyMipBias = 4f;
        [Tooltip("Load up to two intermediate levels on the way to a requested page.")]
        public bool prefetch = true;

        [Header("Sampling")]
        [Range(1, 8)] public int maxAnisotropy = 8;
        [Tooltip("Offset added to the mip level chosen when sampling; positive is blurrier, negative is sharper.")]
        public float mipBias;

        /// <summary>Writes these settings over the library's defaults.</summary>
        internal void Apply(ref AgesVtQuality q)
        {
            q.max_uploads_per_frame = (uint)Mathf.Max(0, maxUploadsPerFrame);
            q.max_uploads_per_frame_editor = (uint)Mathf.Max(0, maxUploadsPerFrameInEditor);
            q.max_pages_produced_per_frame = (uint)Mathf.Max(0, maxPagesPerFrame);
            q.max_pages_produced_per_frame_editor = (uint)Mathf.Max(0, maxPagesPerFrameInEditor);
            q.max_continuous_updates = (uint)Mathf.Max(0, maxContinuousUpdates);
            q.max_continuous_updates_editor = (uint)Mathf.Max(0, maxContinuousUpdatesInEditor);
            q.page_free_threshold = (uint)Mathf.Max(0, pageFreeThreshold);
            q.max_anisotropy = (uint)Mathf.Max(1, maxAnisotropy);
            q.residency_max_mip_bias = maxResidencyMipBias;
            q.mip_bias = mipBias;
            q.flags = AgesVtH.AGES_VT_QUALITY_SORT_BY_PRIORITY
                      | (residencyMipBias ? AgesVtH.AGES_VT_QUALITY_RESIDENCY_MIP_BIAS : 0u)
                      | (prefetch ? AgesVtH.AGES_VT_QUALITY_PREFETCH : 0u);
        }
    }
}
