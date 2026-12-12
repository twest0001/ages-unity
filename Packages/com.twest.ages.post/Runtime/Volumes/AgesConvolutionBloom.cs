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
    [Serializable, VolumeComponentMenu("AGES/Convolution Bloom"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesConvolutionBloom : VolumeComponent
    {
        [Tooltip("Turn convolution bloom on.")]
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("Strength of the bloom; 0 turns it off and higher is a stronger glow.")]
        public MinFloatParameter intensity = new MinFloatParameter(1f, 0f);
        [Tooltip("Kernel size relative to the shorter side of the view.")]
        public ClampedFloatParameter size = new ClampedFloatParameter(1f, 0f, 1f);
        [Tooltip("How far light scatters through the bloom; higher spreads it wider.")]
        public MinFloatParameter scatterDispersion = new MinFloatParameter(1f, 0f);
        [Tooltip("Kernel image that shapes the bloom glow.")]
        public AgesBloomKernelParameter kernel = new AgesBloomKernelParameter(null);
        [Tooltip("Texture of smudges and dust lit by bright areas; empty uses none.")]
        public Texture2DParameter dirtMask = new Texture2DParameter(null);
        [Tooltip("How visible the dirt mask is; 0 hides it.")]
        public MinFloatParameter dirtIntensity = new MinFloatParameter(0f, 0f);

        public bool IsActive() => enable.value && intensity.value > 0f;
    }
}
