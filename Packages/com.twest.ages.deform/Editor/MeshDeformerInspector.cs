// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Deform.Editor
{
    /// <summary>Runs a cooked deformer program on a mesh.</summary>
    [CustomEditor(typeof(MeshDeformer)), CanEditMultipleObjects]
    public sealed class MeshDeformerInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var d = (MeshDeformer)target;
            var so = new SerializedObject(d);
            if (!so.FindProperty("deformer").objectReferenceValue)
                yield return AgesIssue.Error("No deformer program assigned: create a deformer graph, then assign the program it makes to Deformer.", d).At("deformer");
        }
    }
}
