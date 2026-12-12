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
    [Serializable, VolumeComponentMenu("AGES/Depth Of Field"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesDepthOfField : VolumeComponent
    {
        [Tooltip("Turn depth of field on.")]
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("Distance in meters that is in focus. 0 turns depth of field off.")]
        public MinFloatParameter focalDistance = new MinFloatParameter(5f, 0f);
        [Tooltip("f-stop. Smaller numbers blur more.")]
        public ClampedFloatParameter aperture = new ClampedFloatParameter(2.8f, 1f, 32f);
        [Tooltip("Number of aperture blades, 4 to 16; sets the polygon shape of bokeh highlights.")]
        public ClampedIntParameter bladeCount = new ClampedIntParameter(7, 4, 16);
        [Tooltip("Widest f-stop of the lens; shapes the blade curvature. 0 = straight blades.")]
        public ClampedFloatParameter minAperture = new ClampedFloatParameter(1.4f, 0f, 32f);
        [Tooltip("Sensor width in mm.")]
        public MinFloatParameter sensorWidth = new MinFloatParameter(36f, 0.1f);
        [Tooltip("Anamorphic squeeze, 1 to 2; 1 gives round bokeh and higher stretches it into ovals.")]
        public ClampedFloatParameter squeeze = new ClampedFloatParameter(1f, 1f, 2f);
        [Tooltip("Twists the bokeh toward the image edges, -10 to 10; 0 is none.")]
        public ClampedFloatParameter swirl = new ClampedFloatParameter(0f, -10f, 10f);
        [Tooltip("Radius of the barrel effect that shapes bokeh toward the image edges.")]
        public MinFloatParameter barrelRadius = new MinFloatParameter(5f, 0f);
        [Tooltip("Length of the lens barrel for the barrel effect; 0 adds no barrel effect.")]
        public MinFloatParameter barrelLength = new MinFloatParameter(0f, 0f);

        public bool IsActive() => enable.value && focalDistance.value > 0f;
    }
}
