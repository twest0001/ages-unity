// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Window/AGES/Many Lights/Debugger: counts and sizes of the last rendered
// camera, setup problems and the debug views.
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.ManyLight.Editor
{
    public sealed class AgesManyLightDebuggerWindow : AgesWindow
    {
        StatsPanel _stats;

        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Many Lights/Debugger")]
        static void Open() => GetWindow<AgesManyLightDebuggerWindow>("Many Lights");

        protected override void BuildContent(VisualElement content)
        {
            var view = new EnumField("Debug view", AgesManyLightRendererFeature.DebugView);
            view.RegisterValueChangedCallback(e =>
            {
                AgesManyLightRendererFeature.DebugView = (AgesManyLightDebugView)e.newValue;
                SceneView.RepaintAll();
            });
            content.Add(view);
            _stats = new StatsPanel();
            content.Add(_stats);
        }

        protected override void OnRefresh()
        {
            if (_stats == null) return;
            var s = AgesManyLightRendererFeature.Stats;
            _stats.Set("Lights in the scene", AgesManyLightSource.All.Count.ToString());
            if (s.camera != null)
            {
                _stats.Set("Camera", s.camera);
                _stats.Set("Lights in view", s.lightsInView.ToString());
                _stats.Set("View", $"{s.viewSize.x} x {s.viewSize.y}");
                _stats.Set("Samples", $"{s.sampleSize.x} x {s.sampleSize.y}");
                _stats.Set("Light cells", $"{s.grid.x} x {s.grid.y} x {s.grid.z}");
                _stats.Set("GPU memory", $"{s.bufferBytes / (1024f * 1024f):0.0} MB");
                _stats.Set("Hardware rays", s.hardwareRays ? "on" : "off");
                _stats.Set("History", s.historyValid ? "valid" : "reset");
            }
            Issues.Set(AgesManyLightSetupCheck.Issues());
        }
    }
}
