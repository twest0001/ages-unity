// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.ScreenSpace
{
    /// <summary>Marks a light that casts screen-space (contact) shadows.</summary>
    [AddComponentMenu("AGES/Screen Space Lighting/Contact Shadow Light")]
    [RequireComponent(typeof(Light)), DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.sslight/Editor/Icons/AgesSslightComponent.png")]
    public sealed class AgesContactShadowLight : MonoBehaviour
    {
        [Tooltip("0 uses the volume's length: a screen fraction, or meters when it says so.")]
        [Min(0f)] public float length;
        [Range(0f, 1f)] public float intensity = 1f;
    }
}
