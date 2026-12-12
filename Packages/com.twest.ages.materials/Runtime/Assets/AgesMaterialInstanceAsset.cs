// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>A layered material with some values changed. It shares the material's shaders.</summary>
    [CreateAssetMenu(menuName = "AGES/Materials/Material Instance", fileName = "MaterialInstance")]
    public sealed class AgesMaterialInstanceAsset : ScriptableObject
    {
        public AgesLayeredMaterial material;
        public List<MaterialOverride> overrides = new List<MaterialOverride>();
    }
}
