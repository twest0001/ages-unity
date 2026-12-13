// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Facerig.EditorTools
{
    [CustomEditor(typeof(FaceRigAsset))]
    [CanEditMultipleObjects]
    sealed class FaceRigAssetEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var asset = (FaceRigAsset)target;
            if (!asset.IsCooked)
            {
                body.Add(new Label("Not cooked. Fill it from code with SetBlob, or create the sample from Window > AGES > Face Rig."));
                return;
            }
            body.Add(new Label($"{asset.BlobBytes} bytes, {asset.lodCount} LODs, {asset.correctiveCount} correctives"
                + (asset.SourceVersionText != null ? $", from a version {asset.SourceVersionText} .dna file" : "")));
            var search = new TextField("Search names");
            body.Add(search);
            var lists = new VisualElement();
            body.Add(lists);
            void Fill(string filter)
            {
                lists.Clear();
                Add(lists, "GUI controls", asset.guiNames, filter);
                Add(lists, "Raw controls", asset.rawNames, filter);
                Add(lists, "Joints", asset.jointNames, filter);
                Add(lists, "Blend shapes", asset.blendShapeNames, filter);
                Add(lists, "Maps", asset.animMapNames, filter);
                Add(lists, "Meshes", asset.meshNames ?? new string[0], filter);
            }
            search.RegisterValueChangedCallback(e => Fill(e.newValue));
            Fill("");
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (FaceRigAsset)target;
            if (!string.IsNullOrEmpty(asset.importError))
                yield return AgesIssue.Error("The last import failed: " + asset.importError, asset);
            foreach (var issue in DnaImporterEditor.Diagnose(asset)) yield return issue;
        }

        static void Add(VisualElement parent, string title, string[] names, string filter)
        {
            var shown = names.Where(n => string.IsNullOrEmpty(filter) || n.IndexOf(filter, System.StringComparison.OrdinalIgnoreCase) >= 0).ToList();
            var fold = new Foldout { text = $"{title} ({shown.Count} of {names.Length})", value = false };
            fold.Add(new Label(string.Join("\n", shown)));
            parent.Add(fold);
        }
    }

    [CustomEditor(typeof(AgesFaceRig))]
    sealed class AgesFaceRigEditor : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => AutoBind((AgesFaceRig)target)) { text = "Auto-bind" });
            header.Add(new Button(() => FaceControlBoard.Open((AgesFaceRig)target)) { text = "Control Board" });
        }

        static void AutoBind(AgesFaceRig face)
        {
            Undo.RecordObject(face, "Auto-bind face rig");
            face.AutoBind();
            FaceRigSystem.Invalidate();
            EditorUtility.SetDirty(face);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var face = (AgesFaceRig)target;
            if (face.rig == null)
            {
                yield return AgesIssue.Error("No rig asset: assign a Face Rig asset, or create one from the face model.", face).WithAssignOrCreateAsset<FaceRigAsset>(face, "rig");
                yield break;
            }
            if (!face.rig.IsCooked)
            {
                yield return AgesIssue.Error("The rig asset is not cooked: reimport the face model it was made from, then check the Console for errors.", face.rig).At("rig");
                yield break;
            }
            var missing = face.rig.jointNames.Where((n, i) => i >= face.joints.Length || face.joints[i].target == null).ToList();
            if (missing.Count > 0)
                yield return AgesIssue.Warning($"{missing.Count} joints are not bound: {string.Join(", ", missing.Take(5))}", face)
                    .WithFix("Auto-bind", () => AutoBind(face)).At("joints");
            var bound = new HashSet<int>(face.shapes.Select(s => s.channel));
            if (bound.Count < face.rig.blendShapeNames.Length)
                yield return AgesIssue.Warning($"{face.rig.blendShapeNames.Length - bound.Count} blend shapes are not bound.", face)
                    .WithFix("Auto-bind", () => AutoBind(face)).At("shapes");
            if (!Application.isPlaying && face.Prepare())
            {
                // A bind pose far from the rig's neutral usually means the rig and the mesh disagree on axes or units.
                var neutral = AgesFacerigLibrary.Neutral(face.rig.Register(), face.Info.joint_count);
                int far = 0;
                for (int j = 0; j < neutral.Length && j < face.joints.Length; j++)
                {
                    if (face.joints[j].target == null) continue;
                    var p = new Vector3(neutral[j].pos.x, neutral[j].pos.y, neutral[j].pos.z);
                    if (Vector3.Distance(p, face.joints[j].position) > 0.01f) far++;
                }
                face.Release();
                if (far > 0)
                    yield return AgesIssue.Info($"{far} bones are more than 1 cm from the rig's neutral pose. Keep Apply Mode on OnBindPose unless the rig was authored for this skeleton.", face);
            }
        }
    }
}
