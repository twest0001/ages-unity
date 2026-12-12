// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Terrain
{
    public enum AgesTerrainBlend { Weight = 0, Alpha = 1, Height = 2 }

    /// <summary>One paintable surface layer.</summary>
    [CreateAssetMenu(menuName = "AGES/Terrain/Terrain Layer", fileName = "TerrainLayer")]
    [UnityEngine.Icon("Packages/com.twest.ages.terrain/Editor/Icons/AgesTerrainAsset.png")]
    public sealed class AgesTerrainLayer : ScriptableObject
    {
        [Tooltip("Base color texture of the layer.")]
        public Texture2D albedo;
        [Tooltip("Normal map of the layer.")]
        public Texture2D normal;
        [Tooltip("Height in the blue channel, used by height blending")] public Texture2D mask;
        [Tooltip("Color multiplied with the albedo texture.")]
        public Color tint = Color.white;
        [Tooltip("Meters covered by one texture repeat")] public float tiling = 4f;
        [Tooltip("Smoothness of the surface, 0 to 1; higher is shinier.")]
        [Range(0f, 1f)] public float smoothness = 0.1f;
        [Tooltip("How this layer blends with the ones below: by paint weight, by alpha, or by height.")]
        public AgesTerrainBlend blend = AgesTerrainBlend.Weight;
        [Tooltip("Painting does not rescale this layer")] public bool noWeightBlend;
        [Tooltip("Physics material used for this layer; sets friction and bounciness.")]
        public PhysicsMaterial physicsMaterial;
    }
}
