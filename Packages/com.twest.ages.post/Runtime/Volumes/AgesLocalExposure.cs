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
    public sealed class AgesLocalExposure : VolumeComponent
    {
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("1 = unchanged. Lower values compress bright areas.")]
        public ClampedFloatParameter highlightContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        public ClampedFloatParameter shadowContrast = new ClampedFloatParameter(0.8f, 0f, 1f);
        [Tooltip("Stops above middle grey left untouched.")]
        public ClampedFloatParameter highlightThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        public ClampedFloatParameter shadowThreshold = new ClampedFloatParameter(0f, 0f, 4f);
        public ClampedFloatParameter detailStrength = new ClampedFloatParameter(1f, 0f, 4f);
        public ClampedFloatParameter middleGreyBias = new ClampedFloatParameter(0f, -15f, 15f);

        public bool IsActive() => enable.value &&
            (highlightContrast.value != 1f || shadowContrast.value != 1f || detailStrength.value != 1f);
    }
}
