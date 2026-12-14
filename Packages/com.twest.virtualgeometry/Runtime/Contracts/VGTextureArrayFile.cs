// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// Holds one baked texture array of the texture set as its sub-asset. Its only job is to keep the file binary: projects
    /// that force text serialization would otherwise store the compressed texels as text, at twice their size.
    /// </summary>
    [PreferBinarySerialization]
    public sealed class VGTextureArrayFile : ScriptableObject
    {
    }
}
