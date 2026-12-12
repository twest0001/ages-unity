// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>A camera or player that runtime generators create and clean cells around.</summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Procedural Graph/Generation Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/GenerationSource.png")]
    public sealed class GenerationSource : MonoBehaviour
    {
        [Tooltip("Generate cells in front of this object first.")]
        public bool useDirection = true;
        [Tooltip("Multiplies every generation and cleanup radius for this source.")]
        [Min(0.01f)] public float radiusScale = 1;

        void OnEnable()
        {
            ProceduralRegistry.GenerationSources.Add(this);
            ProceduralWorld.Require(gameObject.scene);
        }

        void OnDisable() => ProceduralRegistry.GenerationSources.Remove(this);
    }
}
