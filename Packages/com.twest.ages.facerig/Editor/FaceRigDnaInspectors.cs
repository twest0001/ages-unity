// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Facerig.EditorTools
{
    [CustomEditor(typeof(AgesFaceExpressions))]
    [CanEditMultipleObjects]
    sealed class AgesFaceExpressionsEditor : AgesInspector
    {
        static readonly (string title, string prefix)[] s_Groups =
        {
            ("Eyes", "eye"), ("Brows", "brow"), ("Jaw", "jaw"), ("Mouth", "mouth"), ("Cheeks, nose and tongue", ""),
        };

        protected override void BuildBody(VisualElement body)
        {
            body.Add(new PropertyField(serializedObject.FindProperty(nameof(AgesFaceExpressions.intensity))));
            var presets = new VisualElement();
            presets.AddToClassList("ages-row");
            presets.style.flexWrap = Wrap.Wrap;
            foreach (var preset in FaceExpressionSet.Presets)
            {
                string name = preset.name;
                presets.Add(new Button(() =>
                {
                    foreach (var t in targets.Cast<AgesFaceExpressions>())
                    {
                        AgesUndo.Record(t, "Face expression preset " + name);
                        t.SetPreset(name);
                    }
                    serializedObject.Update();
                }) { text = name, tooltip = $"Set the weights to the {name} preset" });
            }
            body.Add(presets);

            var weights = serializedObject.FindProperty(nameof(AgesFaceExpressions.weights));
            if (weights.arraySize != FaceExpressionSet.Count)
            {
                weights.arraySize = FaceExpressionSet.Count;
                serializedObject.ApplyModifiedPropertiesWithoutUndo();
            }
            var done = new HashSet<int>();
            foreach (var (title, prefix) in s_Groups)
            {
                var fold = new Foldout { text = title, value = false };
                for (int e = 0; e < FaceExpressionSet.Count; e++)
                {
                    string expression = FaceExpressionSet.Names[e];
                    if (done.Contains(e) || (prefix.Length > 0 && !expression.StartsWith(prefix))) continue;
                    done.Add(e);
                    var slider = new Slider(expression, 0f, 1f) { showInputField = true };
                    slider.BindProperty(weights.GetArrayElementAtIndex(e));
                    fold.Add(slider);
                }
                body.Add(fold);
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var expressions = (AgesFaceExpressions)target;
            var face = expressions.Face;
            if (face == null || face.rig == null)
            {
                yield return AgesIssue.Error("The Face Rig component on this object has no rig asset.", expressions);
                yield break;
            }
            var missing = new List<string>();
            var terms = FaceExpressionSet.Resolve(face.rig.rawNames, missing);
            if (terms.Length == 0)
                yield return AgesIssue.Error("The rig has none of the expression controls (CTRL_expressions.*): use a rig imported from a .dna face file.", face.rig);
            else if (missing.Count > 0)
                yield return AgesIssue.Info($"{missing.Count} mapped controls are not in this rig (older file versions): {string.Join(", ", missing.Take(4))}", face.rig);
        }
    }

    [CustomEditor(typeof(AgesFaceHeadBlend))]
    sealed class AgesFaceHeadBlendEditor : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() =>
            {
                var blend = (AgesFaceHeadBlend)target;
                try { blend.Blend(); }
                catch (System.Exception e) { Debug.LogError($"[ages:facerig] Head blend failed: {e.Message}", blend); }
                Revalidate();
            }) { text = "Blend now", tooltip = "Blend the heads at their weights into this face (in edit mode the result is not saved with the scene)" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var blend = (AgesFaceHeadBlend)target;
            var face = blend.GetComponent<AgesFaceRig>();
            if (blend.heads.Length == 0)
            {
                yield return AgesIssue.Info("Add the heads to blend, each with its imported rig and meshes.", blend).At("heads");
                yield break;
            }
            int renderers = face != null ? face.renderers.Length : 0;
            FaceRigAsset first = null;
            for (int i = 0; i < blend.heads.Length; i++)
            {
                var h = blend.heads[i];
                if (h.rig == null) { yield return AgesIssue.Error($"Head {i} has no rig.", blend).At("heads"); continue; }
                if (!h.rig.IsCooked) { yield return AgesIssue.Error($"Head {i}'s rig is not cooked: reimport its .dna file.", h.rig); continue; }
                if (first == null) first = h.rig;
                else if (h.rig.BlobBytes != first.BlobBytes || h.rig.jointNames.Length != first.jointNames.Length)
                    yield return AgesIssue.Error($"Head {i}'s rig has another layout than head 0's; only heads of one family (same file generation and rig) blend.", h.rig);
                int meshes = h.meshes?.Length ?? 0;
                if (meshes != renderers)
                    yield return AgesIssue.Warning($"Head {i} has {meshes} meshes and the face has {renderers} renderers; renderers without a mesh in every head keep their own.", blend).At("heads");
            }
        }
    }
}
