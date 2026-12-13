// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.IK
{
    /// <summary>
    /// Where a hand takes hold: a short cylinder (a handle, a bar, the rim of a steering wheel). Put it on a child of
    /// the thing that moves and the hand follows. The component's position is the middle of the grasp on the cylinder's
    /// axis; <see cref="Axis"/> is the axis and <see cref="Contact"/> points from the axis to where the palm lands.
    /// </summary>
    [AddComponentMenu("AGES/IK/Grip Point")]
    [UnityEngine.Icon("Packages/com.twest.ages.ik/Editor/Icons/AgesIkComponent.png")]
    [DisallowMultipleComponent]
    public sealed class AgesGripPoint : MonoBehaviour
    {
        [Min(0.001f), Tooltip("Radius of the cylinder in meters (a steering wheel rim is about 0.017).")]
        public float radius = 0.02f;
        [Tooltip("The cylinder's axis, in this transform's space.")] public Vector3 axisLocal = Vector3.forward;
        [Tooltip("Where the palm lands, seen from the axis, in this transform's space. Must not run along the axis.")] public Vector3 contactLocal = Vector3.up;
        [Min(0f), Tooltip("Distance of the finger pads from the surface in meters. 0 = 0.7 cm.")] public float padDistance;
        [Tooltip("Radians the thumb is brought across the palm before it curls. 0 = 0.55.")] public float thumbOpposition;

        public Vector3 Centre => transform.position;
        public Vector3 Axis => SafeAxis(transform.TransformDirection(axisLocal));
        public Vector3 Contact
        {
            get
            {
                var axis = Axis;
                var c = transform.TransformDirection(contactLocal);
                c -= axis * Vector3.Dot(c, axis);
                return c.sqrMagnitude > 1e-8f ? c.normalized : Vector3.Cross(axis, Vector3.up).normalized;
            }
        }

        static Vector3 SafeAxis(Vector3 v) => v.sqrMagnitude > 1e-8f ? v.normalized : Vector3.forward;

        /// <summary>
        /// Makes a grip point on the rim of a wheel. The wheel turns about its local Z; the rim runs in its local XY plane;
        /// angle 0 is local +X and 90 is local +Y. The palm lands on the outer side of the rim, rolled by <paramref name="rollDegrees"/>
        /// about the rim's direction. The default of -60 turns the palm toward the driver (local +Z), where a straight arm can reach it all round the wheel.
        /// </summary>
        public static AgesGripPoint CreateOnRim(Transform wheel, float rimRadius, float tubeRadius, float angleDegrees, float rollDegrees = -60f, string name = null)
        {
            float a = angleDegrees * Mathf.Deg2Rad;
            var radial = new Vector3(Mathf.Cos(a), Mathf.Sin(a), 0f);
            var tangent = new Vector3(-Mathf.Sin(a), Mathf.Cos(a), 0f);
            var go = new GameObject(name ?? "Grip " + Mathf.RoundToInt(angleDegrees));
            go.transform.SetParent(wheel, false);
            go.transform.localPosition = radial * rimRadius;
            var point = go.AddComponent<AgesGripPoint>();
            point.radius = tubeRadius;
            point.axisLocal = Vector3.forward;
            point.contactLocal = Vector3.up;
            // Orient the child so its own axes are the cylinder axis (forward) and the contact direction (up).
            go.transform.localRotation = Quaternion.LookRotation(tangent, Quaternion.AngleAxis(rollDegrees, tangent) * radial);
            return point;
        }

        void OnDrawGizmos()
        {
            var axis = Axis;
            var contact = Contact;
            Gizmos.color = new Color(0.95f, 0.75f, 0.2f);
            Gizmos.DrawLine(Centre - axis * 0.05f, Centre + axis * 0.05f);
            Gizmos.DrawWireSphere(Centre, radius);
            Gizmos.color = new Color(0.3f, 0.8f, 1f);
            Gizmos.DrawRay(Centre, contact * (radius + 0.05f));
        }
    }
}
