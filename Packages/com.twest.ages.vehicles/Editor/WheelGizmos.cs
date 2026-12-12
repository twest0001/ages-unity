// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>
    /// Scene gizmos per wheel: tyre disc and width, suspension travel (yellow up, orange
    /// down), the trace, and in Play mode the contact point and force.
    /// </summary>
    static class WheelGizmos
    {
        [DrawGizmo(GizmoType.Selected | GizmoType.Active | GizmoType.NonSelected | GizmoType.InSelectionHierarchy)]
        static void Draw(AgesVehicleWheel wheel, GizmoType type)
        {
            var setup = wheel.setup;
            if (setup == null) return;
            var vehicle = wheel.Vehicle != null ? wheel.Vehicle : wheel.GetComponentInParent<AgesWheeledVehicle>();
            var root = vehicle != null ? vehicle.transform : wheel.transform;
            bool selected = (type & (GizmoType.Selected | GizmoType.InSelectionHierarchy)) != 0;
            bool simulated = Application.isPlaying && vehicle != null && vehicle.IsSimulating;

            var rest = simulated ? root.TransformPoint(Vector3.Scale(wheel.RestPosition, Inverse(root.lossyScale))) : wheel.transform.position;
            var up = root.up;
            var centre = simulated ? rest + up * wheel.SuspensionOffset : rest;
            var steer = simulated ? Quaternion.AngleAxis(wheel.SteeringAngle, up) : Quaternion.identity;
            var right = steer * root.right;
            var forward = steer * root.forward;

            Handles.color = new Color(0.3f, 0.8f, 1f, selected ? 1f : 0.45f);
            float half = setup.width * 0.5f;
            Handles.DrawWireDisc(centre - right * half, right, setup.radius);
            Handles.DrawWireDisc(centre + right * half, right, setup.radius);
            foreach (var side in new[] { up, -up, forward, -forward })
                Handles.DrawLine(centre + side * setup.radius - right * half, centre + side * setup.radius + right * half);
            if (!selected) return;

            var down = setup.suspensionAxis == Vector3.zero ? -up : root.TransformDirection(setup.suspensionAxis.normalized);
            Handles.color = Color.yellow;
            Handles.DrawLine(rest, rest - down * setup.maxRaise, 3f);
            Handles.color = new Color(1f, 0.55f, 0.1f);
            Handles.DrawLine(rest, rest + down * setup.maxDrop, 3f);
            Handles.color = new Color(1f, 1f, 1f, 0.6f);
            Handles.DrawDottedLine(rest - down * setup.maxRaise, rest + down * (setup.maxDrop + setup.radius), 3f);
            if (setup.sweepShape == SweepShape.Sphere)
                Handles.DrawWireDisc(rest + down * setup.maxDrop, down, half);

            if (!simulated || !wheel.IsGrounded) return;
            Handles.color = wheel.IsSkidding || wheel.IsSlipping ? Color.red : Color.green;
            Handles.DrawWireDisc(wheel.ContactPoint, up, 0.06f);
            // 1 m per 5 kN
            Handles.DrawLine(wheel.ContactPoint, wheel.ContactPoint + wheel.ContactForce * 0.0002f, 3f);
        }

        static Vector3 Inverse(Vector3 s) => new Vector3(s.x != 0 ? 1 / s.x : 0, s.y != 0 ? 1 / s.y : 0, s.z != 0 ? 1 / s.z : 0);
    }
}
