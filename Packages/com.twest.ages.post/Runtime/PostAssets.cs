// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Post
{
    /// <summary>The image a convolution bloom spreads bright light with.</summary>
    [CreateAssetMenu(menuName = "AGES/Post/Bloom Kernel", fileName = "BloomKernel")]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesBloomKernel : ScriptableObject
    {
        [Tooltip("Image that bright light is spread with; its shape becomes the bloom glow.")]
        public Texture2D texture;
        [Tooltip("Where the light source sits in the image, 0..1.")]
        public Vector2 center = new Vector2(0.5f, 0.5f);
    }

    public enum PostQualityPreset
    {
        Desktop = AgesPostH.AGES_POST_PRESET_DESKTOP,
        LowEnd = AgesPostH.AGES_POST_PRESET_LOW_END,
        Cinematic = AgesPostH.AGES_POST_PRESET_CINEMATIC,
    }

}
