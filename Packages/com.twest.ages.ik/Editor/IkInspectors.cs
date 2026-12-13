// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.IK.Editor
{
    [CustomEditor(typeof(AgesIkCharacter))]
    sealed class AgesIkCharacterEditor : UnityEditor.Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var status = new HelpBox("", HelpBoxMessageType.Info);
            root.Add(status);
            InspectorElement.FillDefaultInspector(root, serializedObject, this);
            root.schedule.Execute(() =>
            {
                var c = (AgesIkCharacter)target;
                if (!EditorApplication.isPlaying) { status.text = "IK runs in Play mode."; status.messageType = HelpBoxMessageType.Info; return; }
                status.text = c.Rig != null ? $"Running: {c.Reports.Count} goals." : $"Not running: {c.Error}";
                status.messageType = c.Rig != null ? HelpBoxMessageType.Info : HelpBoxMessageType.Warning;
            }).Every(250);
            return root;
        }
    }

    [CustomEditor(typeof(AgesGripPoint))]
    sealed class AgesGripPointEditor : UnityEditor.Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            root.Add(new HelpBox("The point is the grasp center. The palm lands on the cylinder of the given radius around the axis, " +
                                 "on the side the contact direction points to.", HelpBoxMessageType.Info));
            InspectorElement.FillDefaultInspector(root, serializedObject, this);
            return root;
        }
    }
}
