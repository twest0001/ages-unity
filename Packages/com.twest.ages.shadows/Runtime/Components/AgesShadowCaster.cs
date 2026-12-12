// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Shadows
{
    /// <summary>
    /// Optional per-renderer overrides read by the caster backends. Without it a
    /// renderer is drawn when it moves (Auto).
    /// </summary>
    [AddComponentMenu("AGES/Virtual Shadow Maps/Shadow Caster")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.shadows/Editor/Icons/AgesShadowCaster.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/vsm/EDITOR.md")]
    public sealed class AgesShadowCaster : MonoBehaviour
    {
        [Tooltip("When the shadow pages of this caster are drawn again.")]
        public AgesVsmInvalidation invalidation = AgesVsmInvalidation.Auto;
        [Tooltip("Start it as a moving caster, so its first moves don't redraw the static slice.")]
        public bool oftenMoving;
    }
}
