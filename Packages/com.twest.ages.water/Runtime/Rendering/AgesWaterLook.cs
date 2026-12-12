// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>
    /// Changes to a body's look that apply on top of its Water Material Profile, so two lakes can
    /// share one profile and still differ. Each value applies only when its box is ticked.
    /// </summary>
    [Serializable]
    public struct AgesWaterLookOverrides
    {
        [Tooltip("Replace the profile's reflection roughness.")] public bool overrideRoughness;
        [Range(0.02f, 1f)] public float roughness;
        [Tooltip("Replace the profile's ripple strength.")] public bool overrideRipples;
        [Range(0f, 0.5f)] public float rippleStrength;
        [Tooltip("Make the water clearer or murkier: scales scattering and absorption together.")] public bool overrideClarity;
        [Range(0.1f, 6f), Tooltip("Above 1 is murkier, below 1 is clearer.")] public float murkiness;
        [Tooltip("Tint the water: multiplies the scattered color.")] public bool overrideTint;
        [ColorUsage(false, true)] public Color tint;
        [Tooltip("Scale the amount of foam.")] public bool overrideFoam;
        [Range(0f, 2f)] public float foamAmount;
        [Tooltip("Replace the profile's caustic strength.")] public bool overrideCaustics;
        [Range(0f, 8f)] public float causticStrength;
        [Tooltip("Turn screen-space reflections on or off for this body.")] public bool overrideReflections;
        public bool screenSpaceReflections;

        /// <summary>No overrides.</summary>
        public static AgesWaterLookOverrides None => new AgesWaterLookOverrides
        {
            roughness = 0.08f, rippleStrength = 0.06f, murkiness = 1f, tint = Color.white, foamAmount = 1f,
            causticStrength = 2.5f, screenSpaceReflections = true,
        };

        /// <summary>True when the struct was never filled in (a component added before overrides existed).</summary>
        internal bool IsBlank => murkiness == 0f && tint == default;
    }

    /// <summary>One body's look in the layout the shader reads: <see cref="Stride"/> float4 per body.</summary>
    public static class AgesWaterLook
    {
        /// <summary>float4 per body in the look buffer; the shader's <c>AGES_LOOK_STRIDE</c>.</summary>
        public const int Stride = 8;

        /// <summary>Writes the effective look (profile, then overrides) of one body.</summary>
        public static void Pack(AgesWaterMaterialProfile p, in AgesWaterLookOverrides o, Vector4[] dst, int body)
        {
            if (p == null) p = AgesWaterMaterialProfile.Default;
            bool blank = o.IsBlank;
            float rough = !blank && o.overrideRoughness ? o.roughness : p.roughness;
            float ripples = !blank && o.overrideRipples ? o.rippleStrength : p.rippleStrength;
            float murk = !blank && o.overrideClarity ? o.murkiness : 1f;
            Vector3 scatter = (Vector3)(Vector4)p.scattering.linear * murk;
            Vector3 absorb = (Vector3)(Vector4)p.absorption.linear * murk;
            if (!blank && o.overrideTint)
            {
                var t = o.tint.linear;
                scatter = Vector3.Scale(scatter, new Vector3(t.r, t.g, t.b));
            }
            float foam = !blank && o.overrideFoam ? o.foamAmount : 1f;
            float caustics = !blank && o.overrideCaustics ? o.causticStrength : (p.caustics ? p.causticStrength : 0f);
            bool ssr = !blank && o.overrideReflections ? o.screenSpaceReflections : p.screenSpaceReflections;
            var behind = p.colorScaleBehind.linear;
            var foamColor = p.foamColor.linear;
            int at = body * Stride;
            dst[at + 0] = new Vector4(scatter.x, scatter.y, scatter.z, p.phase);
            dst[at + 1] = new Vector4(absorb.x, absorb.y, absorb.z, p.refraction);
            dst[at + 2] = new Vector4(behind.r, behind.g, behind.b, p.indexOfRefraction);
            dst[at + 3] = new Vector4(foamColor.r, foamColor.g, foamColor.b, foamColor.a * foam);
            dst[at + 4] = new Vector4(rough, ripples, p.rippleScale, p.rippleSpeed);
            dst[at + 5] = new Vector4(p.foamDepth, p.foamWaveHeight, caustics, p.causticScale);
            dst[at + 6] = new Vector4(p.causticSpeed, p.causticDepth, ssr ? p.reflectionStrength : 0f, p.reflectionDistance);
            dst[at + 7] = new Vector4(p.reflectionSteps, p.reflectionThickness, p.flowRippleSpeed, p.flowStretch);
        }
    }
}
