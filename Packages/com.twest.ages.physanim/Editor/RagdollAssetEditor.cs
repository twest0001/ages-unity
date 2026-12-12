// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.PhysAnim.EditorTools
{
    [CustomEditor(typeof(AgesRagdollAsset))]
    public sealed class RagdollAssetEditor : Editor
    {
        VisualElement m_Status;
        string m_Input;

        string Input()
        {
            var asset = (AgesRagdollAsset)target;
            var text = new StringBuilder();
            text.Append(asset.skeleton != null ? asset.skeleton.name : "");
            foreach (var body in asset.bodies) text.Append(JsonUtility.ToJson(body));
            foreach (var joint in asset.joints) text.Append(JsonUtility.ToJson(joint));
            foreach (var control in asset.controls) text.Append(JsonUtility.ToJson(control));
            foreach (var profile in asset.profiles) text.Append(JsonUtility.ToJson(profile));
            foreach (var pair in asset.disabledPairs) text.Append(JsonUtility.ToJson(pair));
            return text.ToString();
        }

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            m_Status = new VisualElement();
            root.Add(m_Status);
            InspectorElement.FillDefaultInspector(root, serializedObject, this);
            // Recook shortly after the last edit.
            // Cooking writes to the asset too: only a change of the authoring data recooks.
            m_Input = Input();
            IVisualElementScheduledItem pending = null;
            root.TrackSerializedObjectValue(serializedObject, _ =>
            {
                var input = Input();
                if (input == m_Input) return;
                m_Input = input;
                if (pending == null) pending = root.schedule.Execute(Recook);
                pending.ExecuteLater(500);
            });
            Refresh();
            return root;
        }

        void Recook()
        {
            var asset = (AgesRagdollAsset)target;
            if (asset == null) return;
            RagdollIssues.Cook(asset);
            serializedObject.Update();
            Refresh();
        }

        void Refresh()
        {
            var asset = (AgesRagdollAsset)target;
            m_Status.Clear();
            if (asset.IsCooked)
                m_Status.Add(new HelpBox($"Cooked, {asset.Blob.Length:N0} bytes.", HelpBoxMessageType.Info));
            else
                m_Status.Add(new HelpBox(string.IsNullOrEmpty(asset.CookError) ? "Not cooked." : asset.CookError,
                                         HelpBoxMessageType.Error));
            m_Status.Add(new Button(Recook) { text = "Cook" });
            foreach (var issue in RagdollIssues.Find(asset))
            {
                var box = new HelpBox(issue.message, HelpBoxMessageType.Warning);
                if (issue.fix != null)
                {
                    var fix = issue.fix;
                    box.Add(new Button(() =>
                    {
                        Undo.RecordObject(asset, "Fix ragdoll");
                        fix();
                        EditorUtility.SetDirty(asset);
                        Recook();
                    }) { text = issue.fixLabel });
                }
                m_Status.Add(box);
            }
        }
    }
}
