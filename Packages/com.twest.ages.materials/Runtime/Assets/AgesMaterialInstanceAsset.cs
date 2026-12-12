// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>A layered material with some values changed. It shares the material's shaders.</summary>
    [CreateAssetMenu(menuName = "AGES/Materials/Material Instance", fileName = "MaterialInstance")]
    [UnityEngine.Icon("Packages/com.twest.ages.materials/Editor/Icons/AgesMaterialsAsset.png")]
    public sealed class AgesMaterialInstanceAsset : ScriptableObject
    {
        [Tooltip("Layered material this instance changes values of.")]
        public AgesLayeredMaterial material;
        [Tooltip("Attribute values that replace those of the material.")]
        public List<MaterialOverride> overrides = new List<MaterialOverride>();
    }
}
