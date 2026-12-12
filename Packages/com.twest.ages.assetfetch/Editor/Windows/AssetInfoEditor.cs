// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Inspector for <see cref="AgesAssetInfo"/>: the facts, and a warning when the licence record is missing.</summary>
    [CustomEditor(typeof(AgesAssetInfo))]
    [CanEditMultipleObjects]
    public sealed class AssetInfoEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var info = (AgesAssetInfo)target;
            if (string.IsNullOrEmpty(info.licenceRecordId))
                yield return AgesIssue.Info("No license record is linked. Window > AGES > Credits > Licenses lists every record.", info);
            else if (LicenceStore.Load().Find(info.licenceRecordId) == null)
                yield return AgesIssue.Warning("The linked license record no longer exists.", info);
        }
    }
}
