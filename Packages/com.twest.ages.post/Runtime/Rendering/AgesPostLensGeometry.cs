// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Post.Rendering
{
    /// <summary>
    /// The physical lens numbers the barrel (cat's-eye) shaping of scattered bokeh needs, from the
    /// same model the native circle of confusion uses: a sensor of the set width, a focal length that
    /// gives the camera's field of view on it, and the aperture and image distance that follow.
    /// All lengths are millimetres.
    /// </summary>
    public readonly struct AgesPostLensGeometry
    {
        public readonly float focalLength, aperture, imageDistance, sensorWidth, sensorHeight, focus;

        AgesPostLensGeometry(float focalLength, float aperture, float imageDistance, float sensorWidth, float sensorHeight, float focus)
        {
            this.focalLength = focalLength;
            this.aperture = aperture;
            this.imageDistance = imageDistance;
            this.sensorWidth = sensorWidth;
            this.sensorHeight = sensorHeight;
            this.focus = focus;
        }

        /// <summary>The geometry for a view; all zero when the lens model is not defined (no f-stop or focus).</summary>
        public static AgesPostLensGeometry Compute(float focalDistanceMeters, float fstop, float sensorWidthMm, float squeeze,
            float aspectRatioScalar, float tanHalfHorizontalFov, float viewWidth, float viewHeight)
        {
            float focus = focalDistanceMeters * 1000f;
            if (!(fstop > 0f) || !(focus > 0f) || !(viewWidth > 0f) || !(viewHeight > 0f) || !(tanHalfHorizontalFov > 0f) ||
                !(aspectRatioScalar > 1.0e-3f))
                return default;
            squeeze = Mathf.Clamp(squeeze, 0.1f, 10f);
            float aspect = viewWidth / viewHeight * aspectRatioScalar;
            float sensorHeight = sensorWidthMm / (aspect / squeeze);
            float tanHalfVertical = tanHalfHorizontalFov * viewHeight / viewWidth;
            float focal = 0.5f * sensorHeight / tanHalfVertical;
            if (!(focus > focal * 1.01f)) focus = focal * 1.01f;
            float imageDistance = 1f / (1f / focal - 1f / focus);
            return new AgesPostLensGeometry(focal, focal / fstop, imageDistance, sensorWidthMm, sensorHeight, focus);
        }

        /// <summary>x aperture diameter, y image distance, z and w sensor size: the shader's _AgesPostLens.</summary>
        public Vector4 LensVector => new Vector4(aperture, imageDistance, sensorWidth, sensorHeight);
        /// <summary>x focus distance: the shader's _AgesPostLens2.</summary>
        public Vector4 FocusVector => new Vector4(focus, 0f, 0f, 0f);
    }
}
