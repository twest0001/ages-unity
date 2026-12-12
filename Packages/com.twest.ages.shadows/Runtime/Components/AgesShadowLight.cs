// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Shadows
{
    /// <summary>
    /// Opts a light into virtual shadow maps: the main directional light, and up to
    /// four spot and point lights per camera. URP Lit takes the sun's virtual shadow
    /// by itself; for spot and point lights it keeps URP's shadows, and shaders that
    /// include AgesShadowsLocal.hlsl read the virtual ones.
    /// </summary>
    [AddComponentMenu("AGES/Virtual Shadow Maps/Shadow Light")]
    [RequireComponent(typeof(Light))]
    [DisallowMultipleComponent, ExecuteAlways]
    [Icon("Packages/com.twest.ages.shadows/Editor/Icons/AgesShadowLight.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/vsm/EDITOR.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesShadowLight : MonoBehaviour
    {
        [Tooltip("Added to the settings' resolution bias for this light. Negative is sharper.")]
        [Range(-3, 3)] public float resolutionBias = 0;
        [Tooltip("Angular diameter of the light source in degrees; larger means softer shadows (the sun is 0.54°).")]
        [Range(0, 10)] public float sunAngle = 0.5357f;
        [Tooltip("Radius of a spot or point light's emitter in meters; larger means softer shadows.")]
        [Range(0, 1)] public float sourceRadius = 0.05f;
        [Tooltip("Scales the sampling jitter of soft shadows.")]
        [Range(0, 4)] public float ditherScale = 1;
        [Tooltip("Never cache this light's pages (for a light that moves every frame).")]
        public bool neverCache;

        static readonly List<AgesShadowLight> s_All = new List<AgesShadowLight>();
        /// <summary>Every enabled component.</summary>
        public static IReadOnlyList<AgesShadowLight> All => s_All;

        Light _light;
        public Light Light => _light != null ? _light : _light = GetComponent<Light>();

        /// <summary>Incremented by <see cref="Invalidate"/>; the world re-renders the light once.</summary>
        public int InvalidateRequests { get; private set; }
        public void Invalidate() => InvalidateRequests++;

        /// <summary>True when this light is shadowed through virtual shadow maps.</summary>
        public bool Casts => isActiveAndEnabled && Light.isActiveAndEnabled && (Light.type == LightType.Directional || IsLocal) &&
                             Light.shadows != LightShadows.None && Light.shadowStrength > 0;

        public bool IsLocal => Light.type == LightType.Spot || Light.type == LightType.Point;

        void OnEnable() { if (!s_All.Contains(this)) s_All.Add(this); }
        void OnDisable() => s_All.Remove(this);
    }
}
