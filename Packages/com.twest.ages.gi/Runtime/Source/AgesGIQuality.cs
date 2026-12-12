// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>
    /// Memory and per-frame budgets of one camera's surface cache and radiance cache,
    /// and the shading settings of the passes. Distances are in metres.
    /// </summary>
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [Ages.EditorKit.AgesDefaultAsset("GI")]
    [CreateAssetMenu(menuName = "AGES/Dynamic Global Illumination/Quality", fileName = "GI Quality")]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiAsset.png")]
    public sealed class AgesGIQuality : ScriptableObject
    {
        [Header("Surface cache")]
        [Tooltip("Atlas edge in texels (multiple of 128).")] [Range(512, 8192)] public int atlasSize = 4096;
        [Tooltip("Most cards the surface cache holds across the scene.")]
        [Range(64, 65536)] public int maxCards = 8192;
        [Tooltip("Smallest card size in texels along one side.")]
        [Range(8, 512)] public int cardMinResolution = 8;
        [Tooltip("Largest card size in texels along one side.")]
        [Range(8, 512)] public int cardMaxResolution = 512;
        [Tooltip("Most cards captured into the atlas each frame; higher updates faster but costs more.")]
        [Min(1)] public int capturesPerFrame = 64;
        [Tooltip("Texel budget for card captures each frame.")]
        [Min(64)] public int captureTexelsPerFrame = 512 * 512;
        [Tooltip("Texel budget for direct lighting of cards each frame.")]
        [Min(64)] public int directTexelsPerFrame = 1024 * 1024;
        [Tooltip("Texel budget for indirect lighting of cards each frame.")]
        [Min(64)] public int indirectTexelsPerFrame = 512 * 512;
        [Tooltip("Distance in meters from the camera beyond which cards are not kept.")]
        [Min(0)] public float cardMaxDistance = 200;
        [Tooltip("Texels per meter of a card 1 m from the camera.")] [Min(1)] public float cardDensity = 100;

        [Header("Radiance cache")]
        [Tooltip("Number of nested probe grids around the camera; more reach farther.")]
        [Range(1, 6)] public int clipmapCount = 4;
        [Tooltip("Probes along each side of one probe grid.")]
        [Range(4, 64)] public int gridResolution = 32;
        [Tooltip("Most radiance probes kept across all grids.")]
        [Range(1, 65536)] public int maxProbes = 4096;
        [Tooltip("Rays traced for probes each frame; higher updates faster but costs more.")]
        [Min(0)] public int probeTracesPerFrame = 256;
        [Tooltip("Resolution in texels of each probe's radiance map.")]
        [Range(4, 64)] public int probeResolution = 16;
        [Tooltip("Frames an unused probe is kept before it is released.")]
        [Min(1)] public int probeKeepFrames = 64;
        [Tooltip("Size in meters of the smallest probe cell; larger grids use multiples of it.")]
        [Min(0.05f)] public float probeCellSize = 1;

        [Header("Shading")]
        [Tooltip("Per-pixel shading settings such as intensity, trace distances and history lengths.")]
        public AgesGiRenderSettings shading = new AgesGiRenderSettings();

        /// <summary>Changes whenever the asset is edited, so views re-apply it.</summary>
        public int Version { get; private set; }

        void OnValidate() => Version++;

        /// <summary>Writes these budgets over the library defaults; the library clamps them.</summary>
        public void Apply(ref AgesGiSettings s)
        {
            uint atlas = (uint)(Mathf.Max(atlasSize, 128) / 128 * 128);
            s.atlas_width = atlas;
            s.atlas_height = atlas;
            s.max_cards = (uint)maxCards;
            s.card_min_res = (uint)cardMinResolution;
            s.card_max_res = (uint)Mathf.Max(cardMaxResolution, cardMinResolution);
            s.captures_per_frame = (uint)capturesPerFrame;
            s.capture_texels_per_frame = (uint)captureTexelsPerFrame;
            s.direct_texels_per_frame = (uint)directTexelsPerFrame;
            s.indirect_texels_per_frame = (uint)indirectTexelsPerFrame;
            s.clipmap_count = (uint)clipmapCount;
            s.grid_resolution = (uint)(gridResolution & ~1);
            s.max_probes = (uint)maxProbes;
            s.probe_traces_per_frame = (uint)probeTracesPerFrame;
            s.probe_resolution = (uint)probeResolution;
            s.probe_keep_frames = (uint)probeKeepFrames;
            s.card_max_distance = cardMaxDistance;
            s.card_density = cardDensity;
            s.probe_cell_size = probeCellSize;
        }
    }
}
