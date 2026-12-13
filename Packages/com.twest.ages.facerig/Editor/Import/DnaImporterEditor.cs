// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Facerig.EditorTools
{
    /// <summary>The .dna importer's inspector: options, what the rig holds, what it leaves out, and the cook status.</summary>
    [CustomEditor(typeof(DnaImporter))]
    public sealed class DnaImporterEditor : ScriptedImporterEditor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.AddToClassList("ages-root");
            var path = ((AssetImporter)target).assetPath;

            var status = new CookStatusView(() => AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceUpdate));
            root.Add(status);
            root.Add(new PropertyField(serializedObject.FindProperty(nameof(DnaImporter.cook)), "Rig"));
            root.Add(new PropertyField(serializedObject.FindProperty(nameof(DnaImporter.meshes)), "Meshes"));
            root.Add(new PropertyField(serializedObject.FindProperty(nameof(DnaImporter.blendShapes)), "Blend shapes"));
            root.Add(new PropertyField(serializedObject.FindProperty(nameof(DnaImporter.material)), "Material"));

            var summary = new Label();
            summary.AddToClassList("ages-wrap-text");
            root.Add(summary);
            var issues = new IssueList();
            root.Add(issues);
            Refresh(path, status, summary, issues);

            root.Add(new IMGUIContainer(ApplyRevertGUI));
            return root;
        }

        static void Refresh(string path, CookStatusView status, Label summary, IssueList issues)
        {
            var rig = AssetDatabase.LoadAssetAtPath<FaceRigAsset>(path);
            if (rig == null)
            {
                status.Set(0, 0, null, false, "The file did not import; see the Console.");
                summary.text = "";
                issues.Set(new AgesIssue[0]);
                return;
            }
            status.Set(rig.BlobBytes, rig.IsCooked ? rig.Register() : 0, null, false,
                string.IsNullOrEmpty(rig.importError) ? null : rig.importError);
            summary.text = !rig.IsCooked ? "" :
                $"File version {rig.SourceVersionText}. {rig.lodCount} levels of detail, {rig.guiNames.Length} GUI and " +
                $"{rig.rawNames.Length} raw controls, {rig.jointNames.Length} bones, {rig.blendShapeNames.Length} blend shapes, " +
                $"{rig.animMapNames.Length} wrinkle maps, {rig.meshNames.Length} meshes.";
            issues.Set(Diagnose(rig));
        }

        /// <summary>What a .dna rig holds that this build does not evaluate, and how it shows.</summary>
        public static IEnumerable<AgesIssue> Diagnose(FaceRigAsset rig)
        {
            if (!rig.IsCooked) yield break;
            uint f = rig.UnsupportedFlags;
            if ((f & AgesFacerigH.AGES_FACERIG_RIG_UNSUPPORTED_POSE_DRIVERS) != 0)
                yield return AgesIssue.Warning("Some pose drivers of the file use a solver this build does not evaluate; their correctives stay at rest.", rig);
            if ((f & AgesFacerigH.AGES_FACERIG_RIG_UNSUPPORTED_TWIST_SWING) != 0)
                yield return AgesIssue.Warning("The file has twist and swing setups (body rigs); they are not evaluated, so twist bones stay at their neutral pose.", rig);
            if ((f & AgesFacerigH.AGES_FACERIG_RIG_UNSUPPORTED_NETWORKS) != 0)
                yield return AgesIssue.Info("The file has learned (neural network) deformers; they are left out. The joint and blend shape rig works without them.", rig);
            if ((f & AgesFacerigH.AGES_FACERIG_RIG_UNSUPPORTED_QUAT_JOINTS) != 0)
                yield return AgesIssue.Warning("Some joint groups of the file are stored as quaternions, which this build does not evaluate; those joints stay at their neutral pose.", rig);
            if (rig.rawNames.Length > 0 && FaceExpressionSet.Resolve(rig.rawNames).Length == 0)
                yield return AgesIssue.Info("The rig has no expression controls (CTRL_expressions.*), so the Face Expressions component cannot drive it; set its controls directly.", rig);
        }
    }
}
