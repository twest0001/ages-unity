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
    public enum PostExposureMethod
    {
        Histogram = AgesPostH.AGES_POST_EXPOSURE_HISTOGRAM,
        Manual = AgesPostH.AGES_POST_EXPOSURE_MANUAL,
    }

    [Serializable]
    public sealed class PostExposureMethodParameter : VolumeParameter<PostExposureMethod>
    {
        public PostExposureMethodParameter(PostExposureMethod value, bool overrideState = false) : base(value, overrideState) { }
    }

    [Serializable]
    public sealed class AgesBloomKernelParameter : VolumeParameter<AgesBloomKernel>
    {
        public AgesBloomKernelParameter(AgesBloomKernel value, bool overrideState = false) : base(value, overrideState) { }
    }

}
