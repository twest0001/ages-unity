// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Volumetrics.EditorTools
{
    [CustomEditor(typeof(AgesSparseVolume))]
    [CanEditMultipleObjects]
    sealed class AgesSparseVolumeInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var volume = (AgesSparseVolume)target;
            if (volume.asset == null)
                yield return AgesIssue.Warning(
                    "Assign a cooked volume (Window > AGES > Volumetrics > Volume Importer).", volume);
            else if (!volume.asset.IsCooked)
                yield return AgesIssue.Error("The asset holds no cooked data: import the source again in Window > AGES > Volumetrics > Volume Importer.", volume.asset);

            var s = volume.transform.lossyScale;
            if (s.x == 0f || s.y == 0f || s.z == 0f)
                yield return AgesIssue.Error("A zero scale axis hides the volume.", volume)
                    .WithFix("Reset the scale to 1", () => { Undo.RecordObject(volume.transform, "Reset scale"); volume.transform.localScale = Vector3.one; });
            if (volume.densityScale <= 0f && volume.emissionScale <= 0f)
                yield return AgesIssue.Info("Density and emission are both zero, so nothing is visible.", volume);
        }
    }
}
