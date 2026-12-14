// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky
{
    /// <summary>A directional light seen by the ambient fill, in URP units (linear colour × intensity).</summary>
    public struct SkyFillLight
    {
        /// <summary>Unit vector from the scene towards the light.</summary>
        public Vector3 directionToLight;
        /// <summary>Linear colour times intensity: what a surface facing the light receives.</summary>
        public Color color;
        /// <summary>True for atmosphere lights (AgesSkyLight): their clear-sky light is already in the capture.</summary>
        public bool inCapture;
    }

    /// <summary>Sky state for the ambient fill.</summary>
    public struct SkyFillSky
    {
        /// <summary>Fraction of the sky covered by cloud, 0-1.</summary>
        public float cloudCover;
        /// <summary>Diffuse transmittance of the cloud deck per colour channel (see <see cref="SkyAmbientFill.CloudTransmittance"/>).</summary>
        public Color cloudTransmittance;
        /// <summary>Ground albedo for the light bounced up from below the horizon.</summary>
        public float groundAlbedo;
        /// <summary>Fraction of a light's normal illuminance the clear sky scatters onto a horizontal surface at high elevation.</summary>
        public float clearSkyScatter;
        /// <summary>Night sky (airglow, starlight) radiance in probe units: see <see cref="SkyAmbientFill.NightSkyRadiance"/>.</summary>
        public Color nightSky;
    }

    /// <summary>
    /// The ambient the sky capture cannot see. The capture renders the atmosphere only: no
    /// clouds, no directional lights other than the atmosphere's own, no night sky, so the
    /// probe fell to zero at night (sun below the horizon, moon a plain light) and stayed
    /// a clear blue sky under storm cloud. This adds, in the probe's own units
    /// (irradiance / pi, pre-exposed, the same units as URP light intensity):
    /// <list type="bullet">
    /// <item>overcast: under the covered fraction of the sky the captured clear sky is replaced by a
    /// CIE overcast dome, L(theta) = Lz (1 + 2 cos theta) / 3, lit by every light through the cloud deck's
    /// diffuse (two-stream) transmittance;</item>
    /// <item>skylight from lights the atmosphere does not render (a moon added as a plain directional
    /// light): the clear sky scatters about 13% of their normal illuminance down, brighter towards the light;</item>
    /// <item>the night sky floor: airglow, starlight and zodiacal light, about 0.002 lux on a clear moonless night;</item>
    /// <item>light bounced from the ground below the horizon.</item>
    /// </list>
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a constant direction table, the same in every session
    public static class SkyAmbientFill
    {
        /// <summary>Horizontal illuminance of a clear moonless night sky (airglow, stars, zodiacal light).</summary>
        public const float NightSkyLux = 0.002f;
        /// <summary>Colour of the night sky glow (airglow is greenish-blue to the eye's rods; kept close to neutral).</summary>
        public static readonly Color NightSkyTint = new Color(0.82f, 0.92f, 1.12f, 1f);
        /// <summary>Cloud volume filled with cloud inside the layer at full coverage (the shape noise leaves gaps).</summary>
        public const float CloudFill = 0.5f;

        const int Rows = 24, Columns = 48;
        static Vector3[] s_Dirs;
        static float[] s_Weights;    // solid angle of each cell
        static float[] s_Basis;      // 9 per direction: 1, y, z, x, xy, yz, 3z^2-1, xz, x^2-y^2

        // Real spherical harmonic constants k_i and band factors A_l, as in SkyAmbient.Probe.
        static readonly double[] s_K = { 0.282095, 0.488603, 0.488603, 0.488603, 1.092548, 1.092548, 0.315392, 1.092548, 0.546274 };

        /// <summary>Night sky radiance in probe units for a pre-exposure: <see cref="NightSkyLux"/> × preExposure / pi.</summary>
        public static Color NightSkyRadiance(float preExposure, float lux = NightSkyLux)
        {
            float u = lux * preExposure / Mathf.PI;
            return new Color(NightSkyTint.r * u, NightSkyTint.g * u, NightSkyTint.b * u, 1f);
        }

        /// <summary>
        /// Diffuse transmittance of a conservative scattering slab (two-stream): T = 1 / (1 + 0.75 tau (1 - g)),
        /// tau = extinction × layer thickness × <see cref="CloudFill"/>. A 1 km stratus deck at 0.02/m lets about
        /// half through; a 6 km storm tower at 0.04/m about 5%. Tinted by the cloud albedo.
        /// </summary>
        public static Color CloudTransmittance(float densityPerM, float thicknessM, float phaseG, Color albedo)
        {
            float tau = Mathf.Max(0f, densityPerM) * Mathf.Max(0f, thicknessM) * CloudFill;
            float g = Mathf.Clamp(phaseG, 0f, 0.95f);
            float t = 1f / (1f + 0.75f * tau * (1f - g));
            return new Color(t * Mathf.Clamp01(albedo.r), t * Mathf.Clamp01(albedo.g), t * Mathf.Clamp01(albedo.b), 1f);
        }

        /// <summary>
        /// The probe to light the scene with: the captured clear sky for the uncovered fraction plus what it misses.
        /// With no cloud, no lights outside the capture and a black night sky it returns <paramref name="captured"/> unchanged.
        /// </summary>
        public static SphericalHarmonicsL2 Compose(SphericalHarmonicsL2 captured, ReadOnlySpan<SkyFillLight> lights, in SkyFillSky sky)
        {
            EnsureTable();
            float cover = Mathf.Clamp01(sky.cloudCover);
            float rho = Mathf.Clamp01(sky.groundAlbedo);
            var t = sky.cloudTransmittance;

            // Per light: horizontal irradiance above the deck, the clear-sky diffuse it causes and that
            // diffuse's normalisation (the sky is brighter towards the light).
            Span<Vector3> lightColor = stackalloc Vector3[lights.Length];
            Span<float> clearNorm = stackalloc float[lights.Length];
            Vector3 overcastDiffuse = default;   // under the deck, horizontal, per channel
            Vector3 groundIrradiance = default;  // horizontal irradiance on the ground the fill adds
            for (int l = 0; l < lights.Length; l++)
            {
                var c = lights[l].color;
                var col = new Vector3(Mathf.Max(0f, c.r), Mathf.Max(0f, c.g), Mathf.Max(0f, c.b));
                lightColor[l] = col;
                float sinH = Mathf.Max(0f, lights[l].directionToLight.normalized.y);
                Vector3 direct = col * sinH;
                Vector3 clearDiffuse = lights[l].inCapture ? Vector3.zero : col * (ClearScatter(sky) * Mathf.Sqrt(sinH));
                Vector3 throughDeck = Vector3.Scale(direct + clearDiffuse, new Vector3(t.r, t.g, t.b));
                overcastDiffuse += throughDeck;
                if (!lights[l].inCapture) groundIrradiance += (1f - cover) * (direct + clearDiffuse);
                groundIrradiance += cover * throughDeck;

                float norm = 0f;   // (1/pi) ∫ w(ω) cosθ dω over the upper hemisphere
                if (!lights[l].inCapture && sinH > 0f)
                    for (int d = 0; d < s_Dirs.Length; d++)
                        if (s_Dirs[d].y > 0f) norm += ClearShape(s_Dirs[d], lights[l].directionToLight) * s_Dirs[d].y * s_Weights[d];
                clearNorm[l] = norm / Mathf.PI;
            }
            var night = new Vector3(Mathf.Max(0f, sky.nightSky.r), Mathf.Max(0f, sky.nightSky.g), Mathf.Max(0f, sky.nightSky.b));
            groundIrradiance += night;
            // CIE overcast: horizontal irradiance = 7/9 Lz in these units.
            Vector3 zenith = overcastDiffuse * (9f / 7f);

            Span<double> sum = stackalloc double[27];
            sum.Clear();
            for (int d = 0; d < s_Dirs.Length; d++)
            {
                var w = s_Dirs[d];
                Vector3 radiance;
                if (w.y > 0f)
                {
                    radiance = night + cover * (1f + 2f * w.y) / 3f * zenith;
                    for (int l = 0; l < lights.Length; l++)
                        if (clearNorm[l] > 0f)
                        {
                            float sinH = Mathf.Max(0f, lights[l].directionToLight.normalized.y);
                            radiance += (1f - cover) * ClearScatter(sky) * Mathf.Sqrt(sinH) *
                                        ClearShape(w, lights[l].directionToLight) / clearNorm[l] * lightColor[l];
                        }
                }
                else radiance = rho * groundIrradiance;
                if (radiance == Vector3.zero) continue;
                float sa = s_Weights[d];
                for (int i = 0; i < 9; i++)
                {
                    double b = s_Basis[d * 9 + i] * sa;
                    sum[i * 3] += radiance.x * b;
                    sum[i * 3 + 1] += radiance.y * b;
                    sum[i * 3 + 2] += radiance.z * b;
                }
            }

            var result = new SphericalHarmonicsL2();
            for (int i = 0; i < 9; i++)
            {
                double band = i == 0 ? 1.0 : i < 4 ? 2.0 / 3.0 : 0.25;
                for (int ch = 0; ch < 3; ch++)
                    result[ch, i] = (1f - cover) * captured[ch, i] + (float)(band * s_K[i] * s_K[i] * sum[i * 3 + ch]);
            }
            return result;
        }

        static float ClearScatter(in SkyFillSky sky) => Mathf.Max(0f, sky.clearSkyScatter);

        // Clear sky lit by one light: brighter towards it (forward scattering), never zero.
        static float ClearShape(Vector3 dir, Vector3 toLight) => 1f + 0.6f * Mathf.Max(0f, Vector3.Dot(dir, toLight.normalized));

        static void EnsureTable()
        {
            if (s_Dirs != null) return;
            var dirs = new Vector3[Rows * Columns];
            var weights = new float[dirs.Length];
            var basis = new float[dirs.Length * 9];
            float dTheta = Mathf.PI / Rows, dPhi = 2f * Mathf.PI / Columns;
            for (int r = 0; r < Rows; r++)
            {
                // Exact solid angle of the band: dPhi × (cos θ0 − cos θ1).
                float t0 = r * dTheta, t1 = t0 + dTheta, theta = t0 + 0.5f * dTheta;
                float band = dPhi * (Mathf.Cos(t0) - Mathf.Cos(t1));
                for (int c = 0; c < Columns; c++)
                {
                    float phi = (c + 0.5f) * dPhi;
                    // θ from +y (up).
                    var v = new Vector3(Mathf.Sin(theta) * Mathf.Cos(phi), Mathf.Cos(theta), Mathf.Sin(theta) * Mathf.Sin(phi));
                    int k = r * Columns + c;
                    dirs[k] = v;
                    weights[k] = band;
                    float x = v.x, y = v.y, z = v.z;
                    basis[k * 9 + 0] = 1f;
                    basis[k * 9 + 1] = y;
                    basis[k * 9 + 2] = z;
                    basis[k * 9 + 3] = x;
                    basis[k * 9 + 4] = x * y;
                    basis[k * 9 + 5] = y * z;
                    basis[k * 9 + 6] = 3f * z * z - 1f;
                    basis[k * 9 + 7] = x * z;
                    basis[k * 9 + 8] = x * x - y * y;
                }
            }
            s_Weights = weights;
            s_Basis = basis;
            s_Dirs = dirs;
        }
    }
}
