// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.ScreenSpace
{
    /// <summary>Unity's camera and clip conventions in ages_sslight's terms.</summary>
    public static class AgesScreenSpaceConventions
    {
        // ages_sslight_frame_input.clip_flags
        public const uint ClipDepthZeroToOne = 1u << 0;
        public const uint ClipReversedZ = 1u << 1;
        public const uint ClipUvYDown = 1u << 2;
        public const uint ClipOrthographic = 1u << 3;

        public static uint ClipFlags(bool orthographic)
        {
            var api = SystemInfo.graphicsDeviceType;
            uint flags = 0;
            if (api != GraphicsDeviceType.OpenGLCore && api != GraphicsDeviceType.OpenGLES3)
                flags |= ClipDepthZeroToOne;
            if (SystemInfo.usesReversedZBuffer) flags |= ClipReversedZ;
            if (SystemInfo.graphicsUVStartsAtTop) flags |= ClipUvYDown;
            if (orthographic) flags |= ClipOrthographic;
            return flags;
        }

        /// <summary>
        /// The library's view space has +z forward; Unity's camera space has -z
        /// forward. Negating the third row of the view matrix and the third column
        /// of the projection leaves their product unchanged.
        /// </summary>
        /// <param name="worldToCamera">Camera.worldToCameraMatrix.</param>
        /// <param name="gpuProjection">GL.GetGPUProjectionMatrix of the unjittered projection.</param>
        public static void ToViewSpace(Matrix4x4 worldToCamera, Matrix4x4 gpuProjection, Vector3 cameraPosition,
                                       out Matrix4x4 cameraRelativeToView, out Matrix4x4 viewToClip)
        {
            cameraRelativeToView = worldToCamera * Matrix4x4.Translate(cameraPosition);
            cameraRelativeToView.SetRow(2, -cameraRelativeToView.GetRow(2));
            viewToClip = gpuProjection;
            viewToClip.SetColumn(2, -viewToClip.GetColumn(2));
        }
    }
}
