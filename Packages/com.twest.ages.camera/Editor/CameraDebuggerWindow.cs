// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cameras.Editor
{
    /// <summary>The blend stacks of every brain in Play mode: rig, layer, weight, age and collision push.</summary>
    public sealed unsafe class CameraDebuggerWindow : AgesWindow
    {
        Label _text;

        protected override string SystemName => CameraSystem.Name;
        protected override string SystemPackage => CameraSystem.Package;
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/Camera/Camera Debugger")]
        [AgesTool(CameraSystem.Package, "Camera Debugger", Description = "Blend stacks of the cameras in Play mode")]
        public static void Open() => GetWindow<CameraDebuggerWindow>("Camera Debugger");

        protected override void BuildContent(VisualElement content)
        {
            _text = new Label();
            _text.selection.isSelectable = true;
            content.Add(_text);
        }

        protected override void OnRefresh()
        {
            if (_text == null) return;
            if (!EditorApplication.isPlaying || AgesCameraWorld.Brains.Count == 0)
            {
                _text.text = "Enter Play mode with a Camera Brain in the scene to see its blend stack.";
                return;
            }
            var handle = CameraSystem.Handle;
            if (!handle.IsAttached) return;
            var entries = stackalloc AgesCameraDebugEntry[32]; // four layers of eight
            var text = new StringBuilder();
            foreach (var brain in AgesCameraWorld.Brains)
            {
                if (!brain || brain.View.id == 0) continue;
                text.AppendLine(brain.name);
                uint count;
                if (handle.Api.debug_stack(handle.Context, brain.View, entries, 32, &count) != AgesAbiH.AGES_OK) continue;
                for (int i = 0; i < (int)count; i++)
                {
                    var e = entries[i];
                    string frozen = (e.flags & AgesCameraH.AGES_CAMERA_ENTRY_FROZEN) != 0 ? ", frozen" : "";
                    text.AppendLine($"    {(RigLayer)e.layer}: {RigName(e.rig)}  weight {e.blend_factor:0.00}  " +
                                    $"age {e.age:0.0} s  push {e.push_factor:0.00}{frozen}");
                }
            }
            _text.text = text.ToString();
        }

        static string RigName(uint id)
        {
            foreach (var subject in Object.FindObjectsByType<AgesCameraSubject>(FindObjectsInactive.Exclude))
                if (subject.set)
                    foreach (var rig in subject.set.rigs)
                        if (AgesCore.NameId(rig.name) == id) return rig.name;
            return id.ToString("x8");
        }
    }
}
