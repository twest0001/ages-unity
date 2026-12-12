// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Settings of the renderer feature. The defaults are the ported source's, with
// lengths converted from centimetres to metres.
using System;
using UnityEngine;

namespace Ages.ManyLight
{
    public enum AgesManyLightResolution { Full = 0, Checkerboard = 1, Half = 2 }

    public enum AgesManyLightDebugView { Off = 0, LightsPerCell = 1, ShadingConfidence = 2, AccumulatedFrames = 3 }

    /// <summary>What the last rendered camera did, for the debugger window.</summary>
    public struct AgesManyLightStats
    {
        public string camera;
        public int lightsInView;
        public Vector2Int viewSize, sampleSize;
        public Vector3Int grid;
        public long bufferBytes;
        public bool hardwareRays, historyValid;
        public int renderedFrame;
    }

    [Serializable]
    public sealed class AgesManyLightQuality
    {
        [Tooltip("Resolution lighting is computed at: full, checkerboard, or half; lower is faster but softer.")]
        public AgesManyLightResolution resolution = AgesManyLightResolution.Half;
        [Tooltip("1, 2 or 4 per downsampled pixel.")] public int samplesPerPixel = 4;

        [Header("Light lists")]
        [Range(8, 256)] public int gridPixelSize = 64;
        [Range(1, 64)] public int gridSlices = 32;
        [Range(1, 256)] public int maxLightsPerCell = 32;
        [Tooltip("Meters; 0 = the camera far plane.")] public float gridMaxDistance = 0f;

        [Header("Sampling")]
        [Tooltip("Pick light samples using the previous frames' results, which reduces noise.")]
        public bool guideByHistory = true;
        [Tooltip("Soften shadows from lights with a size instead of making them hard edged.")]
        public bool softShadows = true;
        [Tooltip("Lowest weight a light sample can have before it is dropped.")]
        public float minSampleWeight = 0.001f;
        [Tooltip("Highest weight a light sample can have when shading a visible point; lower reduces bright noise.")]
        public float maxShadingWeight = 20f;
        [Tooltip("Highest weight a light sample can have when shading a point hidden from the light; lower reduces bright noise.")]
        public float maxShadingWeightHidden = 5f;
        [Tooltip("Weight given to lights hidden from the shaded point when choosing samples.")]
        public float hiddenWeight = 0.1f;
        [Tooltip("Weight given to hidden lights when no valid history is available.")]
        public float hiddenWeightHistoryMiss = 0.4f;

        [Header("Tracing")]
        [Tooltip("Trace shadows against the depth buffer on screen.")]
        public bool screenTraces = true;
        [Tooltip("Trace shadows with hardware ray tracing when the GPU supports it.")]
        public bool hardwareRays = true;
        [Range(1, 256)] public int traceIterations = 50;
        [Tooltip("Maximum distance of a screen-space trace in meters.")]
        public float traceMaxDistance = 1f;
        [Tooltip("How thick surfaces are assumed to be when tracing against depth, in meters; higher misses fewer hits but leaks more.")]
        public float traceDepthThickness = 0.005f;
        [Tooltip("Assumed surface thickness in meters when hardware rays are not used.")]
        public float traceDepthThicknessNoRays = 0.01f;
        [Tooltip("Distance in meters to offset screen traces along the surface normal to avoid self-shadowing.")]
        public float traceNormalBias = 0.0005f;
        [Tooltip("Hardware rays, meters.")] public float rayBias = 0.01f;
        [Tooltip("Distance in meters to offset hardware rays along the surface normal to avoid self-shadowing.")]
        public float rayNormalBias = 0.001f;
        [Tooltip("Distance in meters to pull hardware rays back toward the surface to avoid missing contact shadows.")]
        public float rayPullbackBias = 0.01f;

        [Header("Denoiser")]
        [Tooltip("Blend results over several frames to reduce noise.")]
        public bool temporal = true;
        [Tooltip("Blend results between neighboring pixels to reduce noise.")]
        public bool spatial = true;
        [Tooltip("Minimum number of frames kept when the history is rejected.")]
        public int minFramesOnHistoryMiss = 4;
        [Tooltip("Maximum number of frames blended together; higher is smoother but lags more.")]
        public int maxFramesAccumulated = 12;
        [Tooltip("Strength of the clamp that limits history to the colors of neighboring pixels; higher keeps more history.")]
        public float neighborhoodClampScale = 1f;
        [Tooltip("Largest distance in meters a surface may have moved for its history to still count as valid.")]
        public float historyDistanceThreshold = 0.03f;
        [Tooltip("Weight of depth differences when blending neighbors; higher blends fewer pixels across edges.")]
        public float spatialDepthWeightScale = 10000f;
        [Tooltip("Radius in pixels of the spatial blur.")]
        public float spatialKernelRadius = 8f;
        [Tooltip("Number of neighbor samples taken by the spatial blur; higher is smoother but slower.")]
        public int spatialSamples = 4;
        [Tooltip("Number of frames after a pixel becomes newly visible during which spatial blur is boosted.")]
        public int spatialMaxDisocclusionFrames = 2;
        [Tooltip("Strength of the extra diffuse blur for newly visible pixels.")]
        public float disocclusionDiffuseScale = 2f;
        [Tooltip("Strength of the extra specular blur for newly visible pixels.")]
        public float disocclusionSpecularScale = 1f;
        [Tooltip("Variation in history above which the history is trusted less.")]
        public float historyStdDevThreshold = 0.15f;

        public Vector2Int Downsample => resolution == AgesManyLightResolution.Full ? new Vector2Int(1, 1)
            : resolution == AgesManyLightResolution.Checkerboard ? new Vector2Int(2, 1) : new Vector2Int(2, 2);

        public Vector2Int SampleLayout => samplesPerPixel >= 4 ? new Vector2Int(2, 2)
            : samplesPerPixel >= 2 ? new Vector2Int(2, 1) : new Vector2Int(1, 1);
    }
}
