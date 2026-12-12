// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.Volumetrics.EditorTools
{
    /// <summary>A cooked sparse volume: shows whether it holds data and how big it is.</summary>
    [CustomEditor(typeof(AgesSparseVolumeAsset)), CanEditMultipleObjects]
    sealed class SparseVolumeAssetInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var a = (AgesSparseVolumeAsset)target;
            if (!a.IsCooked)
                yield return AgesIssue.Error("The asset holds no cooked data. Import the source again (Window > AGES > Volumetrics > Volume Importer).", a);
            else
                yield return AgesIssue.Info($"{a.Voxels.x} x {a.Voxels.y} x {a.Voxels.z} voxels, {a.CookedBytes / 1024} KB cooked.", a);
        }
    }

    /// <summary>The renderer feature that marches the volumes.</summary>
    [CustomEditor(typeof(AgesVolumetricsFeature))]
    sealed class VolumetricsFeatureInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesVolumetricsFeature)target;
            if (f.streamingBudgetScale <= 0f)
                yield return AgesIssue.Warning("A streaming budget scale of zero stops volume streaming.", f).At("streamingBudgetScale")
                    .WithFix("Set it to 1", () => AgesUndo.Modify(f, "Set streaming budget scale", () => f.streamingBudgetScale = 1f));
        }
    }
}
