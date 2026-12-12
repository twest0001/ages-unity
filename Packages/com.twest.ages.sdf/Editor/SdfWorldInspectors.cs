// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Ages.Sdf.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Sdf.Editor
{
    /// <summary>The distance-field world that holds every occluder's field; one per scene.</summary>
    [CustomEditor(typeof(SdfWorld)), CanEditMultipleObjects]
    public sealed class SdfWorldInspector : AgesInspector { }

    /// <summary>The URP renderer feature that draws distance-field shadows and the debug view.</summary>
    [CustomEditor(typeof(AgesSdfRendererFeature))]
    public sealed class AgesSdfRendererFeatureInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var f = (AgesSdfRendererFeature)target;
            var so = new SerializedObject(f);
            foreach (string n in new[] { "upload", "globalField" })
            {
                var p = so.FindProperty(n);
                if (p != null && !p.objectReferenceValue)
                {
                    string file = n == "upload" ? "AgesSdfUpload" : "AgesSdfGlobal";
                    yield return AgesIssue.Error($"The {ObjectNames.NicifyVariableName(n).ToLowerInvariant()} compute shader is not assigned.", f).At(n)
                        .WithFix("Assign from package", () => AgesFixes.Assign(f, n,
                            AssetDatabase.LoadAssetAtPath<ComputeShader>($"Packages/com.twest.ages.sdf/Shaders/Unity/{file}.compute")));
                }
            }
        }
    }
}
