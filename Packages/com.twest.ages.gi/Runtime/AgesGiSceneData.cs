// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. What the CPU side (the native ages_gi view plus card capture)
// hands to the renderer feature each frame.
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>Supplies one camera's GI frame. Register with <see cref="AgesGi.Source"/>.</summary>
    public interface IAgesGiSource
    {
        /// <summary>False when there is nothing to light for this camera.</summary>
        bool TryGetFrame(Camera camera, out AgesGiSceneData data);
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesGi
    {
        public static IAgesGiSource Source { get; set; }

        /// <summary>Tile words (card | x &lt;&lt; 16 | y &lt;&lt; 24) for one card's atlas rectangle.</summary>
        public static void AddCardTiles(List<uint> tiles, uint card, uint atlasSize)
        {
            uint width = atlasSize & 0xFFFFu, height = atlasSize >> 16;
            for (uint y = 0; y < (height + 7) / 8; y++)
                for (uint x = 0; x < (width + 7) / 8; x++)
                    tiles.Add(card | x << 16 | y << 24);
        }
    }

    /// <summary>
    /// Buffers hold the records of ages_gi.h as written by view_write, with
    /// positions relative to <see cref="CameraPosition"/>.
    /// </summary>
    public sealed class AgesGiSceneData
    {
        public Vector3 CameraPosition;
        public uint ResetFlags;                     // AGES_GI_RESET_*

        public GraphicsBuffer Cards;                // ages_gi_gpu_card
        public int CardCount;
        public GraphicsBuffer Clipmaps;             // ages_gi_gpu_clipmap
        public int ClipmapCount;
        public GraphicsBuffer Indirection;          // uint
        public GraphicsBuffer Probes;               // ages_gi_gpu_probe
        public int MaxProbes;                       // max_probes and probe_resolution of view_get_settings
        public GraphicsBuffer ProbeTraces;          // uint probe index
        public int ProbeTraceCount;
        public int ProbeResolution = 16;

        public Texture CardAlbedo, CardNormal, CardEmissive, CardDepth;
        public int AtlasWidth, AtlasHeight;
        public readonly List<uint> ResetTiles = new List<uint>();    // captures flagged AGES_GI_CAPTURE_NEW
        public readonly List<uint> DirectTiles = new List<uint>();
        public readonly List<uint> IndirectTiles = new List<uint>();

        /// <summary>Distance field volumes in world units, finest first (1 to 4).</summary>
        public readonly Texture[] DistanceFields = new Texture[4];
        public readonly Bounds[] DistanceFieldBounds = new Bounds[4]; // world space cubes
        public int DistanceFieldCount;

        /// <summary>
        /// Draws this frame's card captures into the capture textures. The renderer
        /// calls it before any pass reads them; null when there is nothing to capture.
        /// </summary>
        public System.Action<UnityEngine.Rendering.CommandBuffer> RecordCapture;

        /// <summary>Every resource the passes bind is there. Buffers must exist even when their count is 0.</summary>
        public bool IsComplete =>
            Cards != null && Clipmaps != null && Indirection != null && Probes != null && ProbeTraces != null &&
            CardAlbedo != null && CardNormal != null && CardEmissive != null && CardDepth != null &&
            AtlasWidth > 0 && AtlasHeight > 0 && MaxProbes > 0 && ProbeResolution > 0;
    }

    [System.Serializable]
    public sealed class AgesGiRenderSettings
    {
        [Tooltip("Brightness multiplier on the indirect light; 1 is unchanged, 0 turns it off.")]
        [Min(0)] public float intensity = 1;
        [Tooltip("Length in meters of the short rays traced from each pixel; longer rays catch farther occluders.")]
        [Min(0)] public float shortRayDistance = 4;
        [Tooltip("How far in meters the screen-space trace searches before falling back to the caches.")]
        [Min(0)] public float screenTraceDistance = 3;
        [Tooltip("Steps per screen-space trace; more steps are more accurate but slower.")]
        [Range(8, 128)] public int screenTraceSteps = 48;
        [Tooltip("Assumed thickness in meters of surfaces in the screen-space trace; larger hits more but can leak.")]
        [Min(0)] public float screenTraceThickness = 0.02f;
        [Tooltip("How far in meters rays traced from radiance probes can travel.")]
        [Min(0)] public float probeRayDistance = 100;
        [Tooltip("How much the radiance cache fills in where the other traces miss, 0 to 1.")]
        [Range(0, 1)] public float probeBlend = 0.1f;
        [Tooltip("Distance in meters within which surface cache lighting uses shadows.")]
        [Min(0)] public float surfaceShadowDistance = 100;
        [Tooltip("How far in meters rays traced from surface cache cards can travel.")]
        [Min(0)] public float surfaceRayDistance = 30;
        [Tooltip("Number of frames the surface cache lighting is averaged over; higher is smoother but lags.")]
        [Range(1, 64)] public int surfaceHistory = 4;
        [Tooltip("Number of frames the screen-space result is averaged over; higher is smoother but lags.")]
        [Range(1, 64)] public int screenHistory = 10;
        [Tooltip("Size in meters of the grid cells used to look up surface cache cards.")]
        [Min(0.1f)] public float cardGridCell = 4;
        [Tooltip("Deferred only. URP's own environment reflections should be turned down.")]
        public bool reflections = false;
        [Tooltip("Surfaces rougher than this, 0 to 1, get no reflections from this system.")]
        [Range(0, 1)] public float reflectionMaxRoughness = 0.4f;
        [Tooltip("Number of frames reflections are averaged over; higher is smoother but lags.")]
        [Range(1, 32)] public int reflectionHistory = 8;
    }
}
