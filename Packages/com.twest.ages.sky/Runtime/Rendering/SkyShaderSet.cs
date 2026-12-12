// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Sky.Rendering
{
    /// <summary>The package's shaders, referenced by the renderer feature so builds include them.</summary>
    [Serializable]
    public sealed class SkyShaderSet
    {
        public Shader composite;
        public ComputeShader luts;
        public ComputeShader volumetricFog;
        public ComputeShader localFog;
        public ComputeShader translucency;
        public ComputeShader capture;
        public ComputeShader ambient;
        public ComputeShader cloudNoise;
        public ComputeShader cloudShadows;
        public ComputeShader cloudTrace;
        public ComputeShader cloudReconstruct;
        public ComputeShader cloudCookie;
        [Header("Cloud noise for seed 0, and blue noise")]
        public Texture3D cloudShapeNoise;
        public Texture3D cloudDetailNoise;
        public Texture2D cloudCoverageMap;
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
