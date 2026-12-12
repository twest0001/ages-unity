// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Post.Rendering;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.Post.Editor
{
    /// <summary>A bloom kernel image: the glare shape convolved with the bright pixels.</summary>
    [CustomEditor(typeof(AgesBloomKernel)), CanEditMultipleObjects]
    sealed class BloomKernelInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var k = (AgesBloomKernel)target;
            if (k.texture == null)
                yield return AgesIssue.Warning("Assign a kernel texture; without one the bloom uses the default kernel image of the package.", k).At("texture");
        }
    }

    /// <summary>Cost limits shared by every camera the post renderer feature draws.</summary>
    [CustomEditor(typeof(AgesPostQualityAsset)), CanEditMultipleObjects]
    sealed class PostQualityAssetInspector : AgesInspector { }

    /// <summary>The renderer feature that runs the post-processing chain.</summary>
    [CustomEditor(typeof(AgesPostRendererFeature))]
    sealed class PostRendererFeatureInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesPostRendererFeature)target;
            if (f.quality == null)
                yield return AgesIssue.Info("No quality asset assigned; the Desktop preset is used.", f).WithAssignOrCreateAsset<AgesPostQualityAsset>(f, "quality", "Create quality asset");
        }
    }
}
