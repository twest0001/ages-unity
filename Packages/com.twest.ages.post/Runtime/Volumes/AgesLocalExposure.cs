// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Volume components. URP's Volume framework blends them; PostSettingsBuilder
// turns the blended values into the library's settings. The initial values here
// are this package's own choices for URP scenes.
using System;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Post
{
    [Serializable, VolumeComponentMenu("AGES/Local Exposure"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesLocalExposure : VolumeComponent
    {
        [Tooltip("Turn local exposure on.")]
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("1 = unchanged. Lower values compress bright areas.")]
        public ClampedFloatParameter highlightContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        [Tooltip("1 = unchanged. Lower values compress dark areas.")]
        public ClampedFloatParameter shadowContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        [Tooltip("Stops above middle gray left untouched.")]
        public ClampedFloatParameter highlightThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        [Tooltip("Stops below middle gray left untouched by the shadow adjustment.")]
        public ClampedFloatParameter shadowThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        [Tooltip("Strength of the local detail, 0 to 4; higher brings out more fine contrast.")]
        public ClampedFloatParameter detailStrength = new ClampedFloatParameter(1f, 0f, 4f);
        [Tooltip("Shifts the middle gray level in stops, -15 to 15; positive brightens the image.")]
        public ClampedFloatParameter middleGreyBias = new ClampedFloatParameter(0f, -15f, 15f);

        public bool IsActive() => enable.value &&
            (highlightContrast.value != 1f || shadowContrast.value != 1f || detailStrength.value != 1f);
    }
}
