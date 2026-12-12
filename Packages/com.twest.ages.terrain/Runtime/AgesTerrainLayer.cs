// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Terrain
{
    public enum AgesTerrainBlend { Weight = 0, Alpha = 1, Height = 2 }

    /// <summary>One paintable surface layer.</summary>
    [CreateAssetMenu(menuName = "AGES/Terrain/Terrain Layer", fileName = "TerrainLayer")]
    public sealed class AgesTerrainLayer : ScriptableObject
    {
        public Texture2D albedo;
        public Texture2D normal;
        [Tooltip("Height in the blue channel, used by height blending")] public Texture2D mask;
        public Color tint = Color.white;
        [Tooltip("Metres covered by one texture repeat")] public float tiling = 4f;
        [Range(0f, 1f)] public float smoothness = 0.1f;
        public AgesTerrainBlend blend = AgesTerrainBlend.Weight;
        [Tooltip("Painting does not rescale this layer")] public bool noWeightBlend;
        public PhysicsMaterial physicsMaterial;
    }
}
