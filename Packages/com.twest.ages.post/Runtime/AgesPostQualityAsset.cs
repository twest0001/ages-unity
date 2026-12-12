// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Post
{
    /// <summary>Cost limits, shared by every camera the renderer feature draws.</summary>
    [CreateAssetMenu(menuName = "AGES/Post/Quality", fileName = "PostQuality")]
    [Ages.EditorKit.AgesDefaultAsset("Post")]
    public sealed class AgesPostQualityAsset : ScriptableObject
    {
        public PostQualityPreset preset = PostQualityPreset.Desktop;
    }
}
