// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Hsm.EditorTools;
using Ages.Samples;
using Ages.SmartObjects.EditorTools;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorTools
{
    [CustomEditor(typeof(VillageDemo))]
    public sealed class VillageDemoEditor : Editor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            var settings = new PropertyField(serializedObject.FindProperty("settings"));
            root.Add(settings);
            foreach (var name in new[] { "agentMesh", "benchMesh", "agentMaterial", "benchMaterial" })
                root.Add(new PropertyField(serializedObject.FindProperty(name)));

            var rebuild = new Button(() =>
            {
                var demo = (VillageDemo)target;
                demo.Teardown();
                demo.Build();
            }) { text = "Rebuild village with these settings" };
            root.Add(rebuild);
            var live = new Label { style = { marginTop = 4, marginBottom = 4 } };
            root.Add(live);
            root.Add(new Button(() => HsmDebuggerWindow.Open()) { text = "State Machine Debugger" });
            root.Add(new Button(() => SmartObjectDebuggerWindow.Open()) { text = "Smart Object Debugger" });
            root.Add(new Button(() => EditorWindow.GetWindow<SwapHistoryWindow>()) { text = "Hot Swap History" });

            void Update()
            {
                if (target == null) return;
                var sim = ((VillageDemo)target).Sim;
                rebuild.SetEnabled(Application.isPlaying);
                live.text = sim == null ? "Enter Play Mode to run the village."
                    : $"frame {sim.Frame}\nclaims {sim.Claims}, lost races {sim.FailedClaims}, releases {sim.Releases}";
            }
            root.schedule.Execute(Update).Every(200);
            Update();
            return root;
        }
    }
}
