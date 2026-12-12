// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Move.EditorTools
{
    /// <summary>The selected motor's capsule, step height, floor normal and perch radius.</summary>
    static class MotorGizmos
    {
        [DrawGizmo(GizmoType.Selected | GizmoType.Active)]
        static void Draw(AgesCharacterMotor motor, GizmoType type)
        {
            var capsule = motor.GetComponent<CapsuleCollider>();
            if (capsule == null) return;
            var t = motor.transform;
            float scale = Mathf.Abs(t.lossyScale.y);
            float radius = capsule.radius * Mathf.Max(Mathf.Abs(t.lossyScale.x), Mathf.Abs(t.lossyScale.z));
            float half = Mathf.Max(capsule.height * 0.5f * scale, radius);
            Vector3 centre = t.TransformPoint(capsule.center);
            Vector3 up = t.up, feet = centre - up * half;

            Handles.color = new Color(0.35f, 0.85f, 0.7f);
            Capsule(centre, up, t.right, t.forward, radius, half);

            var set = motor.movementSet;
            if (set == null) return;
            Handles.color = new Color(1f, 0.8f, 0.2f);
            Vector3 step = feet + up * set.common.maxStepHeight;
            Handles.DrawWireDisc(step, up, radius * 1.25f);
            Handles.Label(step + t.right * radius * 1.3f, $"step {set.common.maxStepHeight:F2} m");
            if (set.common.perchRadiusThreshold > 0)
            {
                Handles.color = new Color(0.8f, 0.5f, 1f);
                Handles.DrawWireDisc(feet, up, Mathf.Max(0, radius - set.common.perchRadiusThreshold));
            }
            if (Physics.Raycast(centre, -up, out var floor, half + 0.3f, ~0, QueryTriggerInteraction.Ignore) && floor.collider != capsule)
            {
                bool walkable = Vector3.Angle(floor.normal, up) <= set.common.maxWalkSlopeAngle;
                Handles.color = walkable ? Color.green : Color.red;
                Handles.DrawAAPolyLine(3f, floor.point, floor.point + floor.normal * 0.6f);
                Handles.Label(floor.point + floor.normal * 0.65f, $"floor {Vector3.Angle(floor.normal, up):F0}°");
            }
        }

        public static void Capsule(Vector3 centre, Vector3 up, Vector3 right, Vector3 forward, float radius, float half)
        {
            Vector3 a = centre + up * (half - radius), b = centre - up * (half - radius);
            Handles.DrawWireDisc(a, up, radius);
            Handles.DrawWireDisc(b, up, radius);
            Handles.DrawLine(a + right * radius, b + right * radius);
            Handles.DrawLine(a - right * radius, b - right * radius);
            Handles.DrawLine(a + forward * radius, b + forward * radius);
            Handles.DrawLine(a - forward * radius, b - forward * radius);
            Handles.DrawWireArc(a, forward, right, 180f, radius);
            Handles.DrawWireArc(a, right, forward, -180f, radius);
            Handles.DrawWireArc(b, forward, right, -180f, radius);
            Handles.DrawWireArc(b, right, forward, 180f, radius);
        }
    }
}
