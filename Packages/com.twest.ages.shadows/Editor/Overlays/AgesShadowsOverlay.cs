// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Shadows.Editor
{
    /// <summary>Scene view: debug view, caching toggle and clipmap level rings.</summary>
    [Overlay(typeof(SceneView), "ages-shadows", "AGES Shadows", defaultDisplay = false)]
    sealed class AgesShadowsOverlay : Overlay
    {
        const string LevelsKey = "Ages.Shadows.Levels";

        internal static bool ShowLevels
        {
            get => EditorPrefs.GetBool(LevelsKey, false);
            set => EditorPrefs.SetBool(LevelsKey, value);
        }

        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement { style = { width = 220 } };
            var view = new EnumField("Debug view", AgesShadowsRendererFeature.DebugViewOverride ?? AgesShadowDebugView.Off);
            view.RegisterValueChangedCallback(e =>
            {
                var v = (AgesShadowDebugView)e.newValue;
                AgesShadowsRendererFeature.DebugViewOverride = v == AgesShadowDebugView.Off ? null : v;
                SceneView.RepaintAll();
                EditorApplication.QueuePlayerLoopUpdate();
            });
            root.Add(view);
            var caching = new Toggle("Caching") { value = AgesShadowWorld.Active == null || !AgesShadowWorld.Active.CachingDisabled };
            caching.RegisterValueChangedCallback(e =>
            {
                if (AgesShadowWorld.Active != null) AgesShadowWorld.Active.CachingDisabled = !e.newValue;
                SceneView.RepaintAll();
            });
            root.Add(caching);
            var feature = AgesShadowsSetup.FindFeature(AgesShadowsSetup.ActiveRenderer());
            var settings = feature != null ? feature.settings : null;
            var separation = new Toggle("Static separation")
            {
                value = settings == null || settings.staticSeparation,
                tooltip = settings != null ? $"Cache static casters apart from moving ones. Edits '{settings.name}'."
                                           : "Assign Shadow Settings on the renderer feature to change this.",
            };
            separation.SetEnabled(settings != null);
            separation.RegisterValueChangedCallback(e =>
            {
                AgesUndo.Modify(settings, "Static Separation", () => settings.staticSeparation = e.newValue);
                SceneView.RepaintAll();
            });
            root.Add(separation);
            var levels = new Toggle("Clipmap rings") { value = ShowLevels, tooltip = "Radius of each clipmap level around the Scene camera." };
            levels.RegisterValueChangedCallback(e =>
            {
                ShowLevels = e.newValue;
                SceneView.RepaintAll();
            });
            root.Add(levels);
            root.Add(new Button(() => AgesShadowsDebuggerWindow.Open()) { text = "Open debugger" });
            return root;
        }

        [InitializeOnLoadMethod]
        static void HookRings() => SceneView.duringSceneGui += DrawRings;

        static void DrawRings(SceneView sceneView)
        {
            if (!ShowLevels || Event.current.type != EventType.Repaint) return;
            var cam = sceneView.camera;
            var feature = AgesShadowsSetup.FindFeature(AgesShadowsSetup.ActiveRenderer());
            var s = feature != null ? feature.settings : null;
            int first = s != null ? s.clipmapFirstLevel : -1, last = s != null ? s.clipmapLastLevel : 15;
            Vector3 c = cam.transform.position;
            c.y = 0;
            for (int level = first; level <= last; level++)
            {
                float r = AgesShadowSettings.LevelRadius(level);
                if (r > cam.farClipPlane) break;
                Handles.color = Color.HSVToRGB(Mathf.Repeat((level - first) * 0.13f, 1), 0.8f, 1);
                Handles.DrawWireDisc(c, Vector3.up, r);
                Handles.Label(c + Vector3.right * r, $"L{level} {r:0.#} m");
            }
        }
    }

    static class AgesShadowGizmos
    {
        [DrawGizmo(GizmoType.Selected | GizmoType.Active)]
        static void Caster(AgesShadowCaster caster, GizmoType type)
        {
            var r = caster.GetComponent<Renderer>();
            if (r == null) return;
            Gizmos.color = caster.invalidation == AgesVsmInvalidation.Static ? new Color(0.4f, 0.7f, 1f) : new Color(1f, 0.7f, 0.3f);
            Gizmos.DrawWireCube(r.bounds.center, r.bounds.size);
        }

        [DrawGizmo(GizmoType.Selected | GizmoType.Active)]
        static void Sun(AgesShadowLight light, GizmoType type)
        {
            if (light.IsLocal)
            {
                Gizmos.color = new Color(1f, 0.85f, 0.3f);
                Gizmos.DrawWireSphere(light.transform.position, light.sourceRadius);
                return;
            }
            Gizmos.color = new Color(1f, 0.85f, 0.3f);
            var t = light.transform;
            for (int i = 0; i < 5; i++)
            {
                Vector3 o = t.position + (i == 0 ? Vector3.zero : Quaternion.AngleAxis(i * 90, t.forward) * t.right * 0.4f);
                Gizmos.DrawRay(o, t.forward * 2);
            }
        }
    }
}
