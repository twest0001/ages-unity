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
        public AgesManyLightResolution resolution = AgesManyLightResolution.Half;
        [Tooltip("1, 2 or 4 per downsampled pixel.")] public int samplesPerPixel = 4;

        [Header("Light lists")]
        [Range(8, 256)] public int gridPixelSize = 64;
        [Range(1, 64)] public int gridSlices = 32;
        [Range(1, 256)] public int maxLightsPerCell = 32;
        [Tooltip("Metres; 0 = the camera far plane.")] public float gridMaxDistance = 0f;

        [Header("Sampling")]
        public bool guideByHistory = true;
        public bool softShadows = true;
        public float minSampleWeight = 0.001f;
        public float maxShadingWeight = 20f;
        public float maxShadingWeightHidden = 5f;
        public float hiddenWeight = 0.1f;
        public float hiddenWeightHistoryMiss = 0.4f;

        [Header("Tracing")]
        public bool screenTraces = true;
        public bool hardwareRays = true;
        [Range(1, 256)] public int traceIterations = 50;
        public float traceMaxDistance = 1f;
        public float traceDepthThickness = 0.005f;
        public float traceDepthThicknessNoRays = 0.01f;
        public float traceNormalBias = 0.0005f;
        [Tooltip("Hardware rays, metres.")] public float rayBias = 0.01f;
        public float rayNormalBias = 0.001f;
        public float rayPullbackBias = 0.01f;

        [Header("Denoiser")]
        public bool temporal = true;
        public bool spatial = true;
        public int minFramesOnHistoryMiss = 4;
        public int maxFramesAccumulated = 12;
        public float neighborhoodClampScale = 1f;
        public float historyDistanceThreshold = 0.03f;
        public float spatialDepthWeightScale = 10000f;
        public float spatialKernelRadius = 8f;
        public int spatialSamples = 4;
        public int spatialMaxDisocclusionFrames = 2;
        public float disocclusionDiffuseScale = 2f;
        public float disocclusionSpecularScale = 1f;
        public float historyStdDevThreshold = 0.15f;

        public Vector2Int Downsample => resolution == AgesManyLightResolution.Full ? new Vector2Int(1, 1)
            : resolution == AgesManyLightResolution.Checkerboard ? new Vector2Int(2, 1) : new Vector2Int(2, 2);

        public Vector2Int SampleLayout => samplesPerPixel >= 4 ? new Vector2Int(2, 2)
            : samplesPerPixel >= 2 ? new Vector2Int(2, 1) : new Vector2Int(1, 1);
    }
}
