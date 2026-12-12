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
    [Serializable, VolumeComponentMenu("AGES/Auto Exposure"), SupportedOnRenderPipeline(typeof(UniversalRenderPipelineAsset))]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesAutoExposure : VolumeComponent
    {
        [Tooltip("Turn auto exposure on.")]
        public BoolParameter enable = new BoolParameter(false);
        [Tooltip("How the scene brightness is measured: from a histogram, or set by hand.")]
        public PostExposureMethodParameter method = new PostExposureMethodParameter(PostExposureMethod.Histogram);
        [Tooltip("Exposure compensation in stops. +1 is twice as bright.")]
        public FloatParameter compensation = new FloatParameter(0f);
        [Tooltip("Lower histogram percentile in percent; darker pixels are ignored when measuring brightness.")]
        public ClampedFloatParameter lowPercent = new ClampedFloatParameter(10f, 0f, 100f);
        [Tooltip("Upper histogram percentile in percent; brighter pixels are ignored when measuring brightness.")]
        public ClampedFloatParameter highPercent = new ClampedFloatParameter(90f, 0f, 100f);
        [Tooltip("Lowest scene brightness (EV100) the exposure adapts to.")]
        public FloatParameter minEv100 = new FloatParameter(-4f);
        [Tooltip("Highest scene brightness (EV100) the exposure adapts to.")]
        public FloatParameter maxEv100 = new FloatParameter(16f);
        [Tooltip("Stops per second toward a brighter scene.")]
        public MinFloatParameter speedUp = new MinFloatParameter(3f, 0.02f);
        [Tooltip("Stops per second the exposure adapts toward a darker scene; higher adapts faster.")]
        public MinFloatParameter speedDown = new MinFloatParameter(1f, 0.02f);
        [Tooltip("Manual only. On: aperture, shutter and ISO set the exposure, which needs physical light values; a default URP scene turns almost black. Off: exposure is 2^compensation.")]
        public BoolParameter usePhysicalCamera = new BoolParameter(false);
        [Tooltip("1/s.")]
        public MinFloatParameter shutterSpeed = new MinFloatParameter(60f, 0.01f);
        [Tooltip("Sensor sensitivity used when the physical camera is on; higher is brighter.")]
        public MinFloatParameter iso = new MinFloatParameter(100f, 1f);

        public bool IsActive() => enable.value;
    }
}
