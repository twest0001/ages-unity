// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Scene view: sun and moon paths, north arrow, modifier volumes, time slider.
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ephem.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    static class EphemGizmos
    {
        const float Radius = 40;
        static readonly DayPath s_Path = new DayPath();
        static AgesDayProfile s_Profile;
        static int s_Version;
        static bool s_Ok;

        [DrawGizmo(GizmoType.Selected)]
        static void Draw(AgesEphemWorld world, GizmoType type)
        {
            var p = world.profile;
            if (p == null) return;
            if (p != s_Profile || p.Version != s_Version)
            {
                s_Profile = p;
                s_Version = p.Version;
                s_Ok = s_Path.Compute(p);
            }
            Vector3 c = world.transform.position;
            float north = (float)p.northOffsetDeg;
            Handles.color = Color.red;
            Vector3 n = Quaternion.Euler(0, north, 0) * Vector3.forward;
            Handles.DrawAAPolyLine(3, c, c + n * Radius);
            Handles.Label(c + n * Radius, "N");
            if (!s_Ok) return;
            Arc(c, s_Path.Sun, new Color(1f, 0.75f, 0.2f));
            Arc(c, s_Path.Moon, new Color(0.55f, 0.65f, 1f));
            if (!world.IsReady) return;
            Handles.color = new Color(1f, 0.75f, 0.2f);
            Handles.DrawAAPolyLine(2, c, c + world.SunDirection * Radius);
        }

        // The part below the horizon is faint.
        static void Arc(Vector3 centre, Vector3[] directions, Color color)
        {
            for (int i = 1; i < directions.Length; i++)
            {
                Handles.color = directions[i].y >= 0 ? color : new Color(color.r, color.g, color.b, 0.2f);
                Handles.DrawLine(centre + directions[i - 1] * Radius, centre + directions[i] * Radius);
            }
        }

        [DrawGizmo(GizmoType.Selected)]
        static void Draw(AgesDayModifier modifier, GizmoType type)
        {
            if (modifier.mode == DayModifierMode.Global) return;
            var shape = modifier.GetComponent<Collider>();
            Gizmos.matrix = modifier.transform.localToWorldMatrix;
            Vector3 s = modifier.transform.lossyScale;
            if (shape is BoxCollider box)
            {
                Gizmos.color = new Color(0.4f, 0.8f, 1f);
                Gizmos.DrawWireCube(box.center, box.size);
                var inner = new Vector3(Shrink(box.size.x, s.x, modifier.blendDistance),
                                        Shrink(box.size.y, s.y, modifier.blendDistance),
                                        Shrink(box.size.z, s.z, modifier.blendDistance));
                Gizmos.color = new Color(0.4f, 0.8f, 1f, 0.4f);
                Gizmos.DrawWireCube(box.center, inner);
            }
            else if (shape is SphereCollider sphere)
            {
                Gizmos.color = new Color(0.4f, 0.8f, 1f);
                Gizmos.DrawWireSphere(sphere.center, sphere.radius);
                Gizmos.color = new Color(0.4f, 0.8f, 1f, 0.4f);
                Gizmos.DrawWireSphere(sphere.center,
                                      Mathf.Max(0, sphere.radius - modifier.blendDistance / Mathf.Max(1e-4f, Mathf.Abs(s.x))));
            }
            Gizmos.matrix = Matrix4x4.identity;
        }

        static float Shrink(float size, float scale, float distance) =>
            Mathf.Max(0, size - 2 * distance / Mathf.Max(1e-4f, Mathf.Abs(scale)));
    }

    [Overlay(typeof(SceneView), "AGES Day Cycle")]
    sealed class DayCycleOverlay : Overlay
    {
        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement { style = { width = 220 } };
            var slider = new Slider("Hour", 0, 24) { showInputField = true };
            if (AgesEphemWorld.Main != null) slider.SetValueWithoutNotify(AgesEphemWorld.Main.previewHour);
            slider.RegisterValueChangedCallback(e =>
            {
                var world = AgesEphemWorld.Main;
                if (world == null) return;
                if (Application.isPlaying)
                {
                    world.SetTime(e.newValue);
                    return;
                }
                Undo.RecordObject(world, "Preview time");
                world.previewHour = e.newValue;
                PrefabUtility.RecordPrefabInstancePropertyModifications(world);
                world.Tick(0);
                SceneView.RepaintAll();
            });
            root.Add(slider);
            return root;
        }
    }
}
