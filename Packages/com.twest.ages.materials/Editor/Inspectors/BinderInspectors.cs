// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.Materials.Editor
{
    /// <summary>Binds a layered material, or an instance of one, to the renderer on this object.</summary>
    [CustomEditor(typeof(AgesMaterialBinder)), CanEditMultipleObjects]
    sealed class MaterialBinderInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (AgesMaterialBinder)target;
            if (b.material == null && b.instanceAsset == null)
                yield return AgesIssue.Warning("Assign a layered material or an instance asset.", b).At("material");
            else if (b.material != null && b.instanceAsset != null && b.instanceAsset.material != b.material)
                yield return AgesIssue.Warning("The instance asset belongs to a different layered material.", b).At("instanceAsset")
                    .WithFix("Use the instance asset's material", () => AgesUndo.Modify(b, "Use instance material", () => b.material = b.instanceAsset.material));
        }
    }

    /// <summary>Overrides for a layered material, saved as an asset.</summary>
    [CustomEditor(typeof(AgesMaterialInstanceAsset)), CanEditMultipleObjects]
    sealed class MaterialInstanceAssetInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var a = (AgesMaterialInstanceAsset)target;
            if (a.material == null)
                yield return AgesIssue.Error("Assign the layered material this instance overrides.", a).WithAssignOrCreateAsset<AgesLayeredMaterial>(a, "material");
        }
    }
}
