// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>
    /// Keeps a mesh out of global illumination while the GI World's automatic objects mode is on.
    /// Put it on a renderer, or on a parent with Include Children to cover a whole branch.
    /// </summary>
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [AddComponentMenu("AGES/Dynamic Global Illumination/GI Opt Out")]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiComponent.png")]
    public sealed class AgesGIOptOut : MonoBehaviour
    {
        [Tooltip("Also exclude every renderer below this object.")]
        public bool includeChildren = true;
    }
}
