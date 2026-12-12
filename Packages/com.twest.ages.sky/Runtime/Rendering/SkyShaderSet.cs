// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Sky.Rendering
{
    /// <summary>The package's shaders, referenced by the renderer feature so builds include them.</summary>
    [Serializable]
    public sealed class SkyShaderSet
    {
        [Tooltip("Shader that composites the sky onto the camera image.")]
        public Shader composite;
        [Tooltip("Compute shader that builds the atmosphere lookup tables.")]
        public ComputeShader luts;
        [Tooltip("Compute shader for volumetric fog.")]
        public ComputeShader volumetricFog;
        [Tooltip("Compute shader for local fog volumes.")]
        public ComputeShader localFog;
        [Tooltip("Compute shader for sky lighting on translucent surfaces.")]
        public ComputeShader translucency;
        [Tooltip("Compute shader for sky captures.")]
        public ComputeShader capture;
        [Tooltip("Compute shader for ambient sky lighting.")]
        public ComputeShader ambient;
        [Tooltip("Compute shader that generates the cloud noise.")]
        public ComputeShader cloudNoise;
        [Tooltip("Compute shader that renders the cloud shadows.")]
        public ComputeShader cloudShadows;
        [Tooltip("Compute shader that traces the clouds.")]
        public ComputeShader cloudTrace;
        [Tooltip("Compute shader that reconstructs the cloud image at full resolution.")]
        public ComputeShader cloudReconstruct;
        [Tooltip("Compute shader that makes the cloud light cookie.")]
        public ComputeShader cloudCookie;
        [Header("Cloud noise for seed 0, and blue noise")]
        [Tooltip("Prebuilt 3D noise that shapes clouds, made for seed 0.")]
        public Texture3D cloudShapeNoise;
        [Tooltip("Prebuilt 3D noise that adds cloud detail, made for seed 0.")]
        public Texture3D cloudDetailNoise;
        [Tooltip("Prebuilt coverage map for clouds, made for seed 0.")]
        public Texture2D cloudCoverageMap;
        [Tooltip("Blue noise texture used to reduce banding in sampling.")]
        public Texture2D blueNoise;

        public bool IsComplete =>
            composite != null && luts != null && volumetricFog != null && localFog != null &&
            translucency != null && capture != null && ambient != null && cloudNoise != null &&
            cloudShadows != null && cloudTrace != null && cloudReconstruct != null && cloudCookie != null &&
            cloudShapeNoise != null &&
            cloudDetailNoise != null && cloudCoverageMap != null && blueNoise != null;

#if UNITY_EDITOR
        internal bool Assign()
        {
            const string root = "Packages/com.twest.ages.sky/Shaders/Unity/";
            bool changed = false;
            Load(ref composite, root + "AgesSkyComposite.shader", ref changed);
            Load(ref luts, root + "AgesSkyLuts.compute", ref changed);
            Load(ref volumetricFog, root + "AgesSkyVolumetricFog.compute", ref changed);
            Load(ref localFog, root + "AgesSkyLocalFog.compute", ref changed);
            Load(ref translucency, root + "AgesSkyTranslucency.compute", ref changed);
            Load(ref capture, root + "AgesSkyCapture.compute", ref changed);
            Load(ref ambient, root + "AgesSkyAmbient.compute", ref changed);
            Load(ref cloudShadows, root + "AgesSkyCloudShadows.compute", ref changed);
            Load(ref cloudTrace, root + "AgesSkyCloudTrace.compute", ref changed);
            Load(ref cloudReconstruct, root + "AgesSkyCloudReconstruct.compute", ref changed);
            Load(ref cloudCookie, root + "AgesSkyCloudCookie.compute", ref changed);
            const string package = "Packages/com.twest.ages.sky/";
            Load(ref cloudNoise, package + "ShaderLibrary/Clouds/AgesSkyCloudNoise.compute", ref changed);
            Load(ref cloudShapeNoise, package + "Textures/AgesSkyCloudShapeNoise.asset", ref changed);
            Load(ref cloudDetailNoise, package + "Textures/AgesSkyCloudDetailNoise.asset", ref changed);
            Load(ref cloudCoverageMap, package + "Textures/AgesSkyCloudCoverageMap.asset", ref changed);
            Load(ref blueNoise, package + "Textures/AgesSkyBlueNoise.asset", ref changed);
            return changed;
        }

        static void Load<T>(ref T field, string path, ref bool changed) where T : UnityEngine.Object
        {
            if (field != null) return;
            field = UnityEditor.AssetDatabase.LoadAssetAtPath<T>(path);
            changed |= field != null;
        }
#endif
    }
}
