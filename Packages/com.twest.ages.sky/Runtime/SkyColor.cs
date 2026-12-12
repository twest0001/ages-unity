// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>
    /// The color of a new atmosphere. The library's physical Earth values give a pale, washed sky once a tonemapper has
    /// compressed it; a new atmosphere starts with slightly a bluer Rayleigh color and more ozone so the clear sky is a deeper blue that fades
    /// to a pale band at the horizon. Only a component created from the defaults is affected: a scene that already
    /// holds its own atmosphere values keeps them.
    /// </summary>
    public static class SkyColor
    {
        /// <summary>Multiplies the library's Rayleigh color: less red and green, so the scattered sky is a purer blue without being brighter.</summary>
        public static readonly Color RayleighTint = new Color(0.78f, 0.85f, 1f, 1f);
        /// <summary>Scale on the library's ozone absorption: a deeper blue overhead and at dusk.</summary>
        public const float OzoneScale = 2.2f;

        /// <summary>Applies the deeper-blue defaults to freshly filled atmosphere settings.</summary>
        public static void ApplyDefaults(SkyAtmosphereSettings atmosphere)
        {
            var c = atmosphere.rayleighScattering;
            atmosphere.rayleighScattering = new Color(c.r * RayleighTint.r, c.g * RayleighTint.g, c.b * RayleighTint.b, c.a);
            atmosphere.absorptionScalePerKm *= OzoneScale;
        }
    }
}
