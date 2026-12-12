// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using System;
using UnityEngine;

namespace Ages.Shadows
{
    public enum AgesShadowQuality { Low, Medium, High, Ultra, Custom }

    public enum AgesShadowDebugView
    {
        Off, ShadowMask, TestPattern,
        // Drawn by the page pipeline over the picture.
        ClipmapLevel, VirtualPage, CachedPages, DirtyPages, InvalidatedPages, MergedPages, StaticDynamic, PageAge,
        ClipmapSpace, PhysicalPool,
        // The factors of the camera's spot and point lights, one per colour channel.
        LocalShadows,
    }

    /// <summary>
    /// Virtual shadow map settings: ages_vsm_config in metres and degrees. Level
    /// <i>L</i> of the clipmap covers a radius of 2^(L+1) m around the camera.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Virtual Shadow Maps/Shadow Settings", fileName = "AgesShadowSettings")]
    [Icon("Packages/com.twest.ages.shadows/Editor/Icons/AgesShadowSettings.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/vsm/EDITOR.md")]
    [Ages.EditorKit.AgesDefaultAsset("Shadows")]
    public sealed class AgesShadowSettings : ScriptableObject
    {
        [Tooltip("Physical pages in the shared pool. Each page is 128x128 texels; a static slice doubles the memory.")]
        [Range(64, 16384)] public int maxPhysicalPages = 2048;

        [Tooltip("Finest clipmap level around the camera (radius 2^(level+1) m).")]
        [Range(-8, 20)] public int clipmapFirstLevel = -1;
        [Tooltip("Coarsest clipmap level (radius 2^(level+1) m).")]
        [Range(-8, 24)] public int clipmapLastLevel = 15;
        [Tooltip("Mark pages of coarse levels even where no pixel needs them, so distant lookups always find shadow data.")]
        public bool markCoarsePages = true;
        [Tooltip("Finest level that is always marked.")]
        [Range(-8, 24)] public int firstCoarseLevel = 8;
        [Tooltip("Coarsest level that is always marked.")]
        [Range(-8, 24)] public int lastCoarseLevel = 11;

        [Tooltip("Soft shadow quality (rays and samples per pixel of the shadow-map ray trace).")]
        public AgesShadowQuality quality = AgesShadowQuality.High;
        [Range(0, 64)] public int smrtRays = 7;
        [Range(0, 64)] public int smrtSamplesPerRay = 8;

        [Tooltip("Negative is sharper (more pages), positive is softer (fewer pages).")]
        [Range(-3, 3)] public float resolutionBias = 0;
        [Tooltip("Extra bias while the light is moving, when nothing can be cached.")]
        [Range(-3, 3)] public float resolutionBiasMoving = 0;
        [AgesUnit("texels"), Min(0)] public float normalBias = 0.5f;
        [Tooltip("Length of the short screen-space ray that closes the contact gap, relative to view depth.")]
        [Min(0)] public float screenRayLength = 0.015f;

        [Tooltip("Keep rendered pages between frames; only pages a caster moved in are drawn again.")]
        public bool caching = true;
        [Tooltip("Keep casters that don't move in their own pool slice, so moving ones don't redraw them.")]
        public bool staticSeparation = true;
        [Tooltip("Skip casters hidden behind what a page already holds, using a depth pyramid per page. Costs memory and a pass.")]
        public bool hzbCulling = false;
        [Tooltip("Directional light: draw moving casters only where this frame's pixels can see their shadow. Those pages are then redrawn every frame.")]
        public bool receiverMaskDirectional = false;
        [Tooltip("The same for spot and point lights. Costs a larger mask texture.")]
        public bool receiverMaskLocal = false;
        [Tooltip("Experimental: casters far towards the sun cast soft, prefiltered shadows from coarser levels. " +
                 "Costs a filtered pool and extra pages, and limits the pool to 4096 pages.")]
        public bool prefilteredDistant = false;
        [Tooltip("Raise the bias automatically when the pool runs low.")]
        public bool dynamicResolution = true;
        [Tooltip("Pool load at which the dynamic bias starts to rise.")]
        [Range(0.3f, 1)] public float maxPoolLoad = 0.85f;
        [Tooltip("Frames without a change before a caster is drawn into the static slice.")]
        [Min(1)] public int framesStaticThreshold = 100;
        [Tooltip("Frames a page nobody asks for is kept (0 = for ever).")]
        [Min(0)] public int maxPageAge = 1000;

        [Tooltip("View shown instead of the scene (test pattern: left half shadowed, right half lit).")]
        public AgesShadowDebugView debugView = AgesShadowDebugView.Off;

        /// <summary>Sets the sample counts of <paramref name="q"/> (Custom keeps them).</summary>
        public void ApplyQuality(AgesShadowQuality q)
        {
            quality = q;
            switch (q)
            {
                case AgesShadowQuality.Low: smrtRays = 1; smrtSamplesPerRay = 4; break;
                case AgesShadowQuality.Medium: smrtRays = 4; smrtSamplesPerRay = 4; break;
                case AgesShadowQuality.High: smrtRays = 7; smrtSamplesPerRay = 8; break;
                case AgesShadowQuality.Ultra: smrtRays = 16; smrtSamplesPerRay = 12; break;
            }
        }

        void OnValidate()
        {
            clipmapLastLevel = Mathf.Max(clipmapLastLevel, clipmapFirstLevel);
            clipmapLastLevel = Mathf.Min(clipmapLastLevel, clipmapFirstLevel + 22);
            lastCoarseLevel = Mathf.Max(lastCoarseLevel, firstCoarseLevel);
        }

        /// <summary>Radius of a clipmap level in metres.</summary>
        public static float LevelRadius(int level) => Mathf.Pow(2, level + 1);

        /// <summary>Bytes of the physical pool (the main GPU memory cost).</summary>
        public long PoolBytes => (long)(prefilteredDistant ? Math.Min(maxPhysicalPages, 4096) : maxPhysicalPages) *
            AgesVsmConstants.PageSize * AgesVsmConstants.PageSize * 4 *
            ((caching && staticSeparation ? 2 : 1) + (prefilteredDistant ? 1 : 0));

        /// <summary>Writes the settings over the library's defaults.</summary>
        public void Apply(ref AgesVsmConfig c)
        {
            c.max_physical_pages = (uint)maxPhysicalPages;
            // Filtered pages are 130 texels wide: a pool 128 pages wide would not fit in a texture.
            if (prefilteredDistant) c.max_texture_dim = Math.Min(c.max_texture_dim, 8192u);
            c.clipmap_first_level = clipmapFirstLevel;
            c.clipmap_last_level = clipmapLastLevel;
            c.clipmap_first_coarse_level = markCoarsePages ? (firstCoarseLevel == -1 ? -2 : firstCoarseLevel) : -1;
            c.clipmap_last_coarse_level = lastCoarseLevel;
            c.smrt_ray_count_directional = smrtRays;
            c.smrt_samples_per_ray_directional = smrtSamplesPerRay;
            c.resolution_lod_bias_directional = resolutionBias;
            c.resolution_lod_bias_directional_moving = resolutionBiasMoving;
            c.normal_bias = normalBias;
            c.screen_ray_length = screenRayLength;
            c.dynamic_res_max_page_pool_load = maxPoolLoad;
            c.frames_static_threshold = (uint)framesStaticThreshold;
            c.max_page_age_frames = (uint)maxPageAge;
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_CACHE, caching);
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_STATIC_SEPARATE, caching && staticSeparation);
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_DYNAMIC_RESOLUTION, dynamicResolution);
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_HZB_OCCLUSION, hzbCulling);
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_RECEIVER_MASK_DIRECTIONAL, receiverMaskDirectional);
            Flag(ref c, AgesVsmH.AGES_VSM_CFG_RECEIVER_MASK_LOCAL, receiverMaskLocal);
        }

        static void Flag(ref AgesVsmConfig c, uint bit, bool on) => c.flags = on ? c.flags | bit : c.flags & ~bit;
    }
}
