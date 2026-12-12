// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Ephem;
using UnityEngine;
using SkyLight = Ages.Sky.Components.AgesSkyLight;

namespace AgesEphemSample
{
    /// <summary>
    /// Feeds the moon's phase and height into the AGES sky: the sky computes both
    /// lights' colour and intensity, the day cycle only aims them.
    /// </summary>
    [ExecuteAlways]
    public sealed class EphemSkyBridge : MonoBehaviour
    {
        public AgesEphemWorld world;
        public SkyLight moonSkyLight;
        [Tooltip("Illuminance of a full moon high in the sky, in the sky light's units.")]
        public float fullMoonLux = 0.05f;

        void OnEnable()
        {
            if (world != null) world.FrameUpdated += Apply;
        }

        void OnDisable()
        {
            if (world != null) world.FrameUpdated -= Apply;
        }

        void OnValidate()
        {
            if (!isActiveAndEnabled) return;
            OnDisable();
            OnEnable();
        }

        void Apply(AgesEphemWorld source)
        {
            if (moonSkyLight == null || !moonSkyLight.EnsureDefaults()) return;
            float lux = fullMoonLux * source.Frame.moon_light_scale;
            if (Mathf.Abs(moonSkyLight.settings.illuminanceLux - lux) <= fullMoonLux * 0.01f) return;
            moonSkyLight.settings.illuminanceLux = lux;
            moonSkyLight.MarkDirty();
        }
    }
}
