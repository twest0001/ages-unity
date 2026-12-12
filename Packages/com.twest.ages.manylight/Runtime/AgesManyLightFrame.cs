// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// What the renderer feature needs each frame: the constant block, the light
// buffers and a few sizes. Normally produced by the native ages_manylight
// library (build_frame); AgesManyLightManagedSource is a stand-in until that
// binding exists.
using System.Runtime.InteropServices;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.ManyLight
{
    /// <summary>C# twin of ages_manylight_gpu_constants (416 bytes). Hand-written: keep in step with the header.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AgesManyLightGpuConstants
    {
        public Matrix4x4 worldCrToClip;
        public Matrix4x4 clipToWorldCr;
        public Matrix4x4 prevWorldCrToClip;
        public Vector4 cameraForwardNear;
        public Vector4 viewSize;
        public Vector4 downsampledSize;
        public int4 sampleLayout;
        public int4 grid;
        public Vector4 gridZ;
        public int4 counts;
        public Vector4 sampling;
        public Vector4 shading;
        public Vector4 temporal;
        public Vector4 spatial;
        public Vector4 spatial2;
        public Vector4 screenTrace;
        public int4 hash;

        public const int Size = 416;
        public const int ClipDepthZeroToOne = 1 << 0;
        public const int ClipReversedZ = 1 << 1;
        public const int ClipUvYDown = 1 << 2;
        public const int HistoryValid = 1 << 9;
        public const int FeatureShift = 16;
        public const int FeatureGuideByHistory = 1 << 0;
        public const int FeatureTemporal = 1 << 1;
        public const int FeatureSpatial = 1 << 2;
        public const int FeatureScreenTraces = 1 << 3;
        public const int FeatureHardwareRays = 1 << 4;
        public const int FeatureSoftShadows = 1 << 5;

        public bool Has(int feature) => (counts.z & (feature << FeatureShift)) != 0;
    }

    /// <summary>C# twin of ages_manylight_gpu_light (80 bytes), camera-relative.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct AgesManyLightGpuLight
    {
        public Vector3 positionCr; public float invRange;
        public Vector3 color; public float sourceRadius;
        public Vector3 direction; public float sourceLength;
        public Vector3 tangent; public uint flags;
        public float spotCosOuter; public float spotScale;
        public float diffuseScale; public float specularScale;

        public const int Size = 80;
    }

    public struct AgesManyLightFrame
    {
        public AgesManyLightGpuConstants constants;
        public GraphicsBuffer lights;      // AgesManyLightGpuLight
        public GraphicsBuffer prevIndex;   // uint, 0xFFFFFFFF = new light
        public GraphicsBuffer powerRatio;  // float
        public bool resetHistory;
    }

    public interface IAgesManyLightFrameSource
    {
        /// <summary>Main thread, once per camera per frame. False: nothing to light.</summary>
        bool TryBuildFrame(Camera camera, int viewWidth, int viewHeight, out AgesManyLightFrame frame);

        void ReleaseCamera(Camera camera);
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesManyLightFrames
    {
        /// <summary>The native binding sets this; when null the feature uses the managed stand-in.</summary>
        public static IAgesManyLightFrameSource Source;
    }
}
