// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Materials.Editor
{
    [CustomEditor(typeof(AgesMaterialLayer)), CanEditMultipleObjects]
    sealed class LayerInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.TrackSerializedObjectValue(serializedObject, _ =>
            {
                foreach (var t in targets) MaterialsSystem.Register((AgesMaterialLayer)t);
            });
        }
    }

    [CustomEditor(typeof(AgesMaterialBlend)), CanEditMultipleObjects]
    sealed class BlendInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.TrackSerializedObjectValue(serializedObject, _ =>
            {
                foreach (var t in targets) MaterialsSystem.Register((AgesMaterialBlend)t);
            });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var blend = (AgesMaterialBlend)target;
            if ((blend.source == MaskSource.Texture || blend.source == MaskSource.Height) && blend.texture == null)
                yield return AgesIssue.Error("This mask needs a texture: assign one to Texture, or choose another mask source.", target);
        }
    }

    [CustomEditor(typeof(AgesLayeredMaterial))]
    sealed class LayeredMaterialInspector : AgesInspector
    {
        string _error;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() =>
            {
                _error = AgesMaterialCompiler.Compile((AgesLayeredMaterial)target);
                Revalidate();
            }) { text = "Compile shader", tooltip = "Needed after layers, operators or textures change" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var material = (AgesLayeredMaterial)target;
            if (material.entries.Count == 0) yield return AgesIssue.Error("Add a base layer: press + in the Entries list.", target);
            if (material.entries.Count > AgesMaterialsH.AGES_MAT_MAX_ENTRIES)
                yield return AgesIssue.Error($"Only the first {AgesMaterialsH.AGES_MAT_MAX_ENTRIES} entries are used.", target)
                    .WithFix($"Keep the first {AgesMaterialsH.AGES_MAT_MAX_ENTRIES}", () => AgesUndo.Modify(target, "Trim entries", () => material.entries.RemoveRange((int)AgesMaterialsH.AGES_MAT_MAX_ENTRIES, material.entries.Count - (int)AgesMaterialsH.AGES_MAT_MAX_ENTRIES)));
            if (_error != null) yield return AgesIssue.Error(_error, target);
        }
    }
}
