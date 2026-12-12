// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Post
{
    /// <summary>Cost limits, shared by every camera the renderer feature draws.</summary>
    [CreateAssetMenu(menuName = "AGES/Post/Quality", fileName = "PostQuality")]
    [Ages.EditorKit.AgesDefaultAsset("Post")]
    [UnityEngine.Icon("Packages/com.twest.ages.post/Editor/Icons/AgesPostAsset.png")]
    public sealed class AgesPostQualityAsset : ScriptableObject
    {
        [Tooltip("Quality level used by the post effects, such as Desktop.")]
        public PostQualityPreset preset = PostQualityPreset.Desktop;
    }
}
