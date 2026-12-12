// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Post.Rendering
{
    /// <summary>The package's shaders, referenced by the renderer feature so builds include them.</summary>
    [Serializable]
    public sealed class PostShaderSet
    {
        [Tooltip("Compute shader that calculates auto exposure.")]
        public ComputeShader exposure;
        [Tooltip("Compute shader for depth of field.")]
        public ComputeShader depthOfField;
        [Tooltip("Compute shader for convolution bloom.")]
        public ComputeShader bloom;
        [Tooltip("Shader that draws lens flares.")]
        public Shader lensFlares;
        [Tooltip("Shader that draws the scattered bokeh sprites of depth of field.")]
        public Shader dofScatter;
        [Tooltip("Kernel image the convolution bloom uses when no kernel asset is set.")]
        public Texture2D defaultBloomKernel;

        public bool IsComplete => exposure != null;

#if UNITY_EDITOR
        internal bool Assign()
        {
            bool changed = false;
            if (exposure == null)
            {
                exposure = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(
                    "Packages/com.twest.ages.post/Shaders/Unity/AgesPostExposure.compute");
                changed |= exposure != null;
            }
            changed |= Load(ref depthOfField, "AgesPostDof.compute");
            changed |= Load(ref bloom, "AgesPostBloom.compute");
            if (lensFlares == null)
            {
                lensFlares = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>(
                    "Packages/com.twest.ages.post/Shaders/Unity/AgesPostLensFlares.shader");
                changed |= lensFlares != null;
            }
            if (dofScatter == null)
            {
                dofScatter = UnityEditor.AssetDatabase.LoadAssetAtPath<Shader>(
                    "Packages/com.twest.ages.post/Shaders/Unity/AgesPostDofScatter.shader");
                changed |= dofScatter != null;
            }
            if (defaultBloomKernel == null)
            {
                defaultBloomKernel = UnityEditor.AssetDatabase.LoadAssetAtPath<Texture2D>(
                    "Packages/com.twest.ages.post/Textures/AgesDefaultBloomKernel.exr");
                changed |= defaultBloomKernel != null;
            }
            return changed;
        }

        static bool Load(ref ComputeShader shader, string file)
        {
            if (shader != null) return false;
            shader = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>("Packages/com.twest.ages.post/Shaders/Unity/" + file);
            return shader != null;
        }
#endif
    }
}
