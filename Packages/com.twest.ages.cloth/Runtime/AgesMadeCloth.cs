// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>
    /// Sits on the cloth object that Make Cloth created next to an ordinary mesh. It remembers the
    /// mesh renderer that was switched off, so Revert to static mesh can bring it back.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesCloth.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesMadeCloth : MonoBehaviour
    {
        [Tooltip("The original mesh renderer, switched off while the cloth object is in use.")]
        public MeshRenderer original;
        [Tooltip("Pin rule that was used: 0 top edge, 1 top edge and nearby geometry.")]
        public int pinRule;
    }
}
