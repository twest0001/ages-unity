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
    [Serializable, VolumeComponentMenu("AGES/Lens Flares"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesLensFlares : VolumeComponent
    {
        [Tooltip("Turn lens flares on.")]
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("Strength of the flares; 0 turns them off.")]
        public MinFloatParameter intensity = new MinFloatParameter(0.25f, 0f);
        [Tooltip("Color the flares are multiplied by.")]
        public ColorParameter tint = new ColorParameter(Color.white, false, false, true);
        [Tooltip("Only pixels brighter than this make flares. Measured on the exposed scene color, the sum of its three channels: 8 is a very bright light or sun glint in an auto-exposed scene.")]
        public MinFloatParameter threshold = new MinFloatParameter(8f, 0f);
        [Tooltip("Percent of the view width. This is the soft halo around each bright pixel.")]
        public ClampedFloatParameter bokehSize = new ClampedFloatParameter(1.5f, 0f, 32f);
        [Tooltip("How many of the eight ghosts are drawn, starting from the one nearest the light.")]
        public ClampedIntParameter ghostCount = new ClampedIntParameter(4, 0, 8);
        [Tooltip("Size and spread of the ghosts, 1 is the full table.")]
        public ClampedFloatParameter ghostScale = new ClampedFloatParameter(0.6f, 0.1f, 1f);

        public bool IsActive() => enable.value && intensity.value > 0f;
    }
}
