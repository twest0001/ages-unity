// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Reads component settings pasted as text: "Key=Value" lines, optionally in
    /// "Begin Object Class=…" / "End Object" blocks, with values in the source
    /// engine's units (Z up, centimetres, linear or 8-bit colours). Applying them
    /// converts to this package's units.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ComponentText
    {
        public enum Kind { Unknown, Atmosphere, HeightFog, Clouds, FogVolume, Light }

        public sealed class Block
        {
            public string Class = "";
            public Kind Kind;
            public readonly Dictionary<string, string> Values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        }

        static readonly (string token, Kind kind)[] s_Classes =
        {
            ("SkyAtmosphere", Kind.Atmosphere), ("HeightFog", Kind.HeightFog), ("LocalFogVolume", Kind.FogVolume),
            ("VolumetricCloud", Kind.Clouds), ("DirectionalLight", Kind.Light),
        };

        public static List<Block> Parse(string text)
        {
            var blocks = new List<Block>();
            var stack = new Stack<Block>();
            var loose = new Block();
            foreach (var raw in (text ?? "").Split('\n'))
            {
                var line = raw.Trim();
                if (line.StartsWith("Begin Object", StringComparison.OrdinalIgnoreCase))
                {
                    var block = new Block { Class = Token(line, "Class=") ?? Token(line, "Name=") ?? "" };
                    block.Kind = s_Classes.FirstOrDefault(c => block.Class.IndexOf(c.token, StringComparison.OrdinalIgnoreCase) >= 0).kind;
                    stack.Push(block);
                    blocks.Add(block);
                    continue;
                }
                if (line.StartsWith("End Object", StringComparison.OrdinalIgnoreCase))
                {
                    if (stack.Count > 0) stack.Pop();
                    continue;
                }
                int eq = line.IndexOf('=');
                if (eq <= 0 || line.StartsWith("Begin ") || line.StartsWith("CustomProperties")) continue;
                var target = stack.Count > 0 ? stack.Peek() : loose;
                target.Values[line.Substring(0, eq).Trim()] = line.Substring(eq + 1).Trim();
            }
            if (loose.Values.Count > 0) blocks.Add(loose);
            foreach (var b in blocks)
                if (b.Kind == Kind.Unknown) b.Kind = Guess(b);

            // An object is declared once with its class and filled in a second block of
            // the same name: join them.
            var joined = new List<Block>();
            foreach (var group in blocks.Where(b => b.Values.Count > 0 && b.Kind != Kind.Unknown).GroupBy(b => b.Kind))
            {
                var one = new Block { Kind = group.Key };
                foreach (var b in group)
                    foreach (var pair in b.Values)
                        one.Values[pair.Key] = pair.Value;
                joined.Add(one);
            }
            return joined;
        }

        static string Token(string line, string key)
        {
            int at = line.IndexOf(key, StringComparison.OrdinalIgnoreCase);
            if (at < 0) return null;
            var rest = line.Substring(at + key.Length);
            int space = rest.IndexOf(' ');
            return (space < 0 ? rest : rest.Substring(0, space)).Trim('"');
        }

        static Kind Guess(Block b)
        {
            bool Has(params string[] keys) => keys.Any(b.Values.ContainsKey);
            if (Has("RayleighScattering", "RayleighScatteringScale", "BottomRadius", "MieScatteringScale", "AtmosphereHeight")) return Kind.Atmosphere;
            if (Has("FogDensity", "FogHeightFalloff", "bEnableVolumetricFog")) return Kind.HeightFog;
            if (Has("LayerBottomAltitude", "LayerHeight", "TracingMaxDistance")) return Kind.Clouds;
            if (Has("RadialFogExtinction", "HeightFogExtinction", "FogPhaseG")) return Kind.FogVolume;
            if (Has("LightSourceAngle", "AtmosphereSunLightIndex", "AtmosphereSunDiskColorScale")) return Kind.Light;
            return Kind.Unknown;
        }

        // ---- values -------------------------------------------------------------

        public static bool Number(string s, out float value) =>
            float.TryParse(s.Trim().TrimEnd('f'), NumberStyles.Float, CultureInfo.InvariantCulture, out value);

        public static bool Bool(string s) => s.Trim().Equals("True", StringComparison.OrdinalIgnoreCase) || s.Trim() == "1";

        /// <summary>"(R=1.0,G=2,B=3)" or "(X=…)" as named numbers.</summary>
        public static Dictionary<string, float> Tuple(string s)
        {
            var result = new Dictionary<string, float>(StringComparer.OrdinalIgnoreCase);
            foreach (var part in s.Trim().TrimStart('(').TrimEnd(')').Split(','))
            {
                int eq = part.IndexOf('=');
                if (eq > 0 && Number(part.Substring(eq + 1), out float v)) result[part.Substring(0, eq).Trim()] = v;
            }
            return result;
        }

        static float Get(Dictionary<string, float> t, string key) => t.TryGetValue(key, out var v) ? v : 0f;

        /// <summary>A linear colour as the sRGB colour the inspectors edit.</summary>
        public static Color Linear(string s)
        {
            var t = Tuple(s);
            var c = new Color(Get(t, "R"), Get(t, "G"), Get(t, "B"), 1f).gamma;
            c.a = 1f;
            return c;
        }

        /// <summary>An 8-bit sRGB colour.</summary>
        public static Color Bytes(string s)
        {
            var t = Tuple(s);
            return new Color(Get(t, "R") / 255f, Get(t, "G") / 255f, Get(t, "B") / 255f, 1f);
        }

        /// <summary>A position in centimetres with Z up as metres with Y up.</summary>
        public static Vector3 Position(string s)
        {
            var t = Tuple(s);
            return new Vector3(Get(t, "Y"), Get(t, "Z"), Get(t, "X")) * 0.01f;
        }

        // ---- application ----------------------------------------------------------

        /// <summary>Writes the block into a settings object; unknown keys go to <paramref name="skipped"/>.</summary>
        public static int Apply(Block block, object settings, List<string> skipped)
        {
            int applied = 0;
            foreach (var pair in block.Values)
            {
                bool done = settings switch
                {
                    SkyAtmosphereSettings a => Atmosphere(a, pair.Key, pair.Value),
                    SkyHeightFogSettings f => Fog(f, pair.Key, pair.Value),
                    SkyCloudSettings c => Clouds(c, pair.Key, pair.Value),
                    SkyFogVolumeSettings v => Volume(v, pair.Key, pair.Value),
                    SkyLightSettings l => Light(l, pair.Key, pair.Value),
                    _ => false,
                };
                if (done) applied++;
                else if (pair.Key != "RelativeLocation" && pair.Key != "AtmosphereSunLightIndex") skipped.Add(pair.Key);
            }
            return applied;
        }

        static bool F(string value, ref float field, float scale = 1f)
        {
            if (!Number(value, out float v)) return false;
            field = v * scale;
            return true;
        }

        static bool Flag<T>(string value, ref T flags, T bit) where T : struct, Enum
        {
            long f = Convert.ToInt64(flags), b = Convert.ToInt64(bit);
            f = Bool(value) ? f | b : f & ~b;
            flags = (T)Enum.ToObject(typeof(T), f);
            return true;
        }

        const float CmToM = 0.01f;

        static bool Atmosphere(SkyAtmosphereSettings s, string key, string v)
        {
            switch (key)
            {
                case "BottomRadius": return F(v, ref s.groundRadiusKm);
                case "AtmosphereHeight": return F(v, ref s.atmosphereHeightKm);
                case "GroundAlbedo": s.groundAlbedo = Bytes(v); return true;
                case "MultiScatteringFactor": return F(v, ref s.multiScatteringFactor);
                case "TraceSampleCountScale": return F(v, ref s.traceSampleCountScale);
                case "RayleighScattering": s.rayleighScattering = Linear(v); return true;
                case "RayleighScatteringScale": return F(v, ref s.rayleighScatteringScalePerKm);
                case "RayleighExponentialDistribution": return F(v, ref s.rayleighExponentialDistributionKm);
                case "MieScattering": s.mieScattering = Linear(v); return true;
                case "MieScatteringScale": return F(v, ref s.mieScatteringScalePerKm);
                case "MieAbsorption": s.mieAbsorption = Linear(v); return true;
                case "MieAbsorptionScale": return F(v, ref s.mieAbsorptionScalePerKm);
                case "MieAnisotropy": return F(v, ref s.mieAnisotropy);
                case "MieExponentialDistribution": return F(v, ref s.mieExponentialDistributionKm);
                case "OtherAbsorption": s.absorption = Linear(v); return true;
                case "OtherAbsorptionScale": return F(v, ref s.absorptionScalePerKm);
                case "OtherTentDistribution":
                    var t = Tuple(v);
                    if (t.TryGetValue("TipAltitude", out var alt)) s.absorptionTipAltitudeKm = alt;
                    if (t.TryGetValue("TipValue", out var tip)) s.absorptionTipValue = tip;
                    if (t.TryGetValue("Width", out var width)) s.absorptionWidthKm = width;
                    return t.Count > 0;
                case "SkyLuminanceFactor": s.skyLuminanceFactor = Linear(v); return true;
                case "SkyAndAerialPerspectiveLuminanceFactor": s.skyAndApLuminanceFactor = Linear(v); return true;
                case "AerialPespectiveViewDistanceScale": return F(v, ref s.aerialPerspectiveViewDistanceScale);
                case "AerialPerspectiveStartDepth": return F(v, ref s.aerialPerspectiveStartDepthKm);
                case "HeightFogContribution": return F(v, ref s.heightFogContribution);
                case "TransmittanceMinLightElevationAngle": return F(v, ref s.transmittanceMinLightElevationDeg);
                default: return false;
            }
        }

        static bool Fog(SkyHeightFogSettings s, string key, string v)
        {
            switch (key)
            {
                // Stored per centimetre divided by 1000: per metre is a tenth of the number shown.
                case "FogDensity": return F(v, ref s.densityPerM, 0.1f);
                case "FogHeightFalloff": return F(v, ref s.heightFalloffPerM, 0.1f);
                case "SecondFogData":
                    var t = Tuple(v);
                    if (t.TryGetValue("FogDensity", out var d)) s.secondDensityPerM = d * 0.1f;
                    if (t.TryGetValue("FogHeightFalloff", out var falloff)) s.secondHeightFalloffPerM = falloff * 0.1f;
                    if (t.TryGetValue("FogHeightOffset", out var offset)) s.secondHeightOffsetM = offset * CmToM;
                    return t.Count > 0;
                case "FogInscatteringLuminance": s.inscatteringLuminance = Linear(v); return true;
                case "SkyAtmosphereAmbientContributionColorScale": s.skyAtmosphereAmbientContributionColorScale = Linear(v); return true;
                case "DirectionalInscatteringLuminance": s.directionalInscatteringLuminance = Linear(v); return true;
                case "DirectionalInscatteringExponent": return F(v, ref s.directionalInscatteringExponent);
                case "DirectionalInscatteringStartDistance": return F(v, ref s.directionalInscatteringStartDistanceM, CmToM);
                case "FogMaxOpacity": return F(v, ref s.maxOpacity);
                case "StartDistance": return F(v, ref s.startDistanceM, CmToM);
                case "EndDistance": return F(v, ref s.endDistanceM, CmToM);
                case "FogCutoffDistance": return F(v, ref s.cutoffDistanceM, CmToM);
                case "InscatteringColorCubemapAngle": return F(v, ref s.inscatteringTextureAngleDeg);
                case "InscatteringTextureTint": s.inscatteringTextureTint = Linear(v); return true;
                case "FullyDirectionalInscatteringColorDistance": return F(v, ref s.fullyDirectionalInscatteringDistanceM, CmToM);
                case "NonDirectionalInscatteringColorDistance": return F(v, ref s.nonDirectionalInscatteringDistanceM, CmToM);
                case "SkyLightCaptureAffectsHeightFogStrength": return F(v, ref s.skyLightAffectsFogStrength);
                case "SkyLightCaptureAffectsHeightFogRoughness": return F(v, ref s.skyLightAffectsFogRoughness);
                case "bEnableVolumetricFog": return Flag(v, ref s.flags, HeightFogFlags.VolumetricFog);
                case "bOverrideLightColorsWithFogInscatteringColors": return Flag(v, ref s.flags, HeightFogFlags.OverrideLightColors);
                case "VolumetricFogScatteringDistribution": return F(v, ref s.volumetricScatteringDistribution);
                case "VolumetricFogAlbedo": s.volumetricAlbedo = Bytes(v); return true;
                case "VolumetricFogEmissive": s.volumetricEmissive = Linear(v); return true;
                case "VolumetricFogExtinctionScale": return F(v, ref s.volumetricExtinctionScale);
                case "VolumetricFogDistance": return F(v, ref s.volumetricDistanceM, CmToM);
                case "VolumetricFogStartDistance": return F(v, ref s.volumetricStartDistanceM, CmToM);
                case "VolumetricFogNearFadeInDistance": return F(v, ref s.volumetricNearFadeInDistanceM, CmToM);
                case "VolumetricFogStaticLightingScatteringIntensity": return F(v, ref s.volumetricStaticLightingScatteringIntensity);
                default: return false;
            }
        }

        static bool Clouds(SkyCloudSettings s, string key, string v)
        {
            switch (key)
            {
                case "LayerBottomAltitude": return F(v, ref s.layerBottomAltitudeKm);
                case "LayerHeight": return F(v, ref s.layerHeightKm);
                case "TracingStartMaxDistance": return F(v, ref s.tracingStartMaxDistanceKm);
                case "TracingStartDistanceFromCamera": return F(v, ref s.tracingStartDistanceFromCameraKm);
                case "TracingMaxDistance": return F(v, ref s.tracingMaxDistanceKm);
                case "PlanetRadius": return F(v, ref s.planetRadiusKm);
                case "GroundAlbedo": s.groundAlbedo = Bytes(v); return true;
                case "SkyLightCloudBottomOcclusion": return F(v, ref s.skyLightCloudBottomOcclusion);
                case "ViewSampleCountScale": return F(v, ref s.viewSampleCountScale);
                case "ShadowViewSampleCountScale": return F(v, ref s.shadowViewSampleCountScale);
                case "ShadowTracingDistance": return F(v, ref s.shadowTracingDistanceKm);
                case "StopTracingTransmittanceThreshold": return F(v, ref s.stopTracingTransmittanceThreshold);
                default: return false;
            }
        }

        static bool Volume(SkyFogVolumeSettings s, string key, string v)
        {
            switch (key)
            {
                case "RadialFogExtinction": return F(v, ref s.radialDensity);
                case "HeightFogExtinction": return F(v, ref s.heightDensity);
                case "HeightFogFalloff": return F(v, ref s.heightFalloff);
                case "HeightFogOffset": return F(v, ref s.heightOffset);
                case "FogPhaseG": return F(v, ref s.phaseG);
                case "FogAlbedo": s.albedo = Linear(v); return true;
                case "FogEmissive": s.emissive = Linear(v); return true;
                case "FogSortPriority":
                    if (!Number(v, out var priority)) return false;
                    s.sortPriority = Mathf.RoundToInt(priority);
                    return true;
                default: return false;
            }
        }

        static bool Light(SkyLightSettings s, string key, string v)
        {
            switch (key)
            {
                case "Intensity": return F(v, ref s.illuminanceLux);
                case "LightColor": s.color = Bytes(v); return true;
                case "LightSourceAngle": return F(v, ref s.discHalfApexAngleDeg, 0.5f);
                case "AtmosphereSunDiskColorScale": s.discColorScale = Linear(v); return true;
                case "CloudShadowStrength": return F(v, ref s.cloudShadowStrength);
                case "CloudShadowOnAtmosphereStrength": return F(v, ref s.cloudShadowOnAtmosphereStrength);
                case "CloudShadowOnSurfaceStrength": return F(v, ref s.cloudShadowOnSurfaceStrength);
                case "CloudShadowExtent": return F(v, ref s.cloudShadowExtentKm);
                case "CloudShadowMapResolutionScale": return F(v, ref s.cloudShadowMapResolutionScale);
                case "CloudShadowRaySampleCountScale": return F(v, ref s.cloudShadowRaySampleCountScale);
                case "CloudShadowDepthBias": return F(v, ref s.cloudShadowDepthBias);
                case "CloudScatteredLuminanceScale": s.cloudScatteredLuminanceScale = Linear(v); return true;
                default: return false;
            }
        }
    }
}
