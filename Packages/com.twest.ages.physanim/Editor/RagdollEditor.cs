// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.PhysAnim.EditorTools
{
    [CustomEditor(typeof(AgesRagdoll)), CanEditMultipleObjects]
    public sealed class RagdollEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var status = new HelpBox("", HelpBoxMessageType.Info);
            root.Add(status);
            InspectorElement.FillDefaultInspector(root, serializedObject, this);

            var tests = new VisualElement { style = { flexDirection = FlexDirection.Row, flexWrap = Wrap.Wrap, marginTop = 6 } };
            void Test(string label, Action<AgesRagdoll> run) => tests.Add(new Button(() =>
            {
                foreach (var t in targets) run((AgesRagdoll)t);
            }) { text = label });
            Test("Activate", r => r.Activate(0.2f));
            Test("Drop", r => r.Drop());
            Test("Hit", r =>
            {
                var bodies = r.asset != null ? r.asset.bodies : null;
                if (bodies == null || bodies.Count == 0) return;
                var bone = bodies[UnityEngine.Random.Range(0, bodies.Count)].bone;
                var forward = r.Root.forward;
                r.Hit(bone, -forward * 30f, r.Root.position + Vector3.up);
            });
            Test("Get up", r => r.GetUp());
            Test("Deactivate", r => r.Deactivate(0.2f));
            root.Add(tests);

            root.schedule.Execute(() =>
            {
                var r = (AgesRagdoll)target;
                if (r == null) return;
                tests.SetEnabled(Application.isPlaying);
                status.messageType = r.asset != null && r.asset.IsCooked ? HelpBoxMessageType.Info : HelpBoxMessageType.Warning;
                status.text = r.asset == null ? "Assign a Ragdoll asset (GameObject > AGES > Physics Animation > Set Up Ragdoll)."
                    : !r.asset.IsCooked ? "The asset is not cooked: " + r.asset.CookError
                    : r.IsActive ? $"Active: {r.BodyCount} bodies, {r.simulationSpace} space."
                    : "Ready. The test buttons work in Play mode.";
            }).Every(250);
            return root;
        }
    }
}
