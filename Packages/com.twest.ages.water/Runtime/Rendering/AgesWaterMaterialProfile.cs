// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Water
{
    /// <summary>
    /// How a water body looks: the colour of the water as light passes through it, the foam, the
    /// ripples and the reflections. Assign it to an ocean, lake or river's Material Profile.
    /// The defaults give clear blue-green sea water.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Water/Water Material Profile", fileName = "Water Material Profile")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterAsset.png")]
    public sealed class AgesWaterMaterialProfile : ScriptableObject
    {
        [Header("Water volume")]
        [Tooltip("Light the water sends back to the eye, per meter. Brighter makes cloudier, more opaque water.")]
        [ColorUsage(false, true)] public Color scattering = new Color(0.012f, 0.05f, 0.075f);
        [Tooltip("Light the water absorbs, per meter. Red goes first in real water, so a high red value gives blue-green water.")]
        [ColorUsage(false, true)] public Color absorption = new Color(0.42f, 0.07f, 0.035f);
        [Range(-0.95f, 0.95f), Tooltip("Which way scattered light goes. Positive favours light that keeps going forward.")]
        public float phase = 0.35f;
        [Tooltip("Tint of the scene seen through shallow water; fades out as the water gets deeper.")]
        public Color colorScaleBehind = Color.white;
        [Min(1.0f), Tooltip("Index of refraction of the water. Air is 1, water is about 1.33.")]
        public float indexOfRefraction = 1.33f;
        [Range(0f, 4f), Tooltip("How much the scene behind the water bends.")]
        public float refraction = 1f;

        [Header("Surface")]
        [Range(0.02f, 1f), Tooltip("Roughness of the reflections. Low is a mirror.")]
        public float roughness = 0.08f;
        [Range(0f, 0.5f), Tooltip("Strength of the small ripples added on top of the waves.")]
        public float rippleStrength = 0.06f;
        [Min(0.01f), Tooltip("Ripples per meter.")] public float rippleScale = 1.4f;
        [Min(0f), Tooltip("How fast the ripples move.")] public float rippleSpeed = 0.5f;

        [Header("Foam")]
        public Color foamColor = new Color(0.9f, 0.94f, 0.96f, 1f);
        [Min(0.01f), Tooltip("Foam appears where the water is shallower than this, m.")] public float foamDepth = 0.35f;
        [Tooltip("Foam appears on wave crests higher than this above the water level, m.")] public float foamWaveHeight = 0.8f;

        [Header("Underwater")]
        [Min(1f), Tooltip("Farthest distance seen underwater, m.")] public float underwaterVisibility = 120f;

        /// <summary>The defaults, used when a body has no profile.</summary>
        public static AgesWaterMaterialProfile Default
        {
            get
            {
                if (s_Default == null)
                {
                    s_Default = CreateInstance<AgesWaterMaterialProfile>();
                    s_Default.name = "Default Water";
                    s_Default.hideFlags = HideFlags.HideAndDontSave;
                }
                return s_Default;
            }
        }
        static AgesWaterMaterialProfile s_Default;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void ResetStatics() => s_Default = null;
    }
}
