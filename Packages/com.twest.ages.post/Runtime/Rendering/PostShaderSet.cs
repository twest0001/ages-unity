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
