// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>What a vehicle attach point is for.</summary>
    public enum AttachKind
    {
        [Tooltip("Where a tow rope or trailer hooks onto this vehicle (rear).")] TowHitch,
        [Tooltip("A recovery eye another vehicle can pull this one by (front).")] TowEye,
        [Tooltip("The drum of a winch: the rope leaves here.")] WinchDrum,
        [Tooltip("A point a winch rope can hook onto: a recovery eye, a pole, a tree stump.")] WinchAnchor,
    }

    /// <summary>
    /// A marked point on a vehicle (or on anything else) where ropes attach. Tow and winch components find these;
    /// the Vehicle Setup window creates a hitch, two recovery eyes and a winch drum.
    /// </summary>
    [AddComponentMenu("AGES/Vehicle Setup/Vehicle Attach Point")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class VehicleAttachPoint : MonoBehaviour
    {
        static readonly List<VehicleAttachPoint> s_All = new List<VehicleAttachPoint>();
        /// <summary>Every enabled attach point.</summary>
        public static IReadOnlyList<VehicleAttachPoint> All => s_All;

        public AttachKind kind = AttachKind.TowHitch;
        [Min(0), Tooltip("Largest pull this point takes, in kN. A rope that pulls harder lets go.")] public float maxLoad = 40f;
        [Tooltip("The body the point is on. Empty: found in the parents.")] public Rigidbody body;

        public Rigidbody Body => body != null ? body : (body = GetComponentInParent<Rigidbody>());
        public Vector3 Position => transform.position;

        void OnEnable() { if (!s_All.Contains(this)) s_All.Add(this); }
        void OnDisable() => s_All.Remove(this);

        /// <summary>Registers the point as enabled does; for tests that run without Play mode.</summary>
        public void OnEnableForTest() => OnEnable();

        /// <summary>The nearest enabled point of a kind within a distance of a position, other than those on <paramref name="exceptBody"/>.</summary>
        public static VehicleAttachPoint Nearest(Vector3 position, AttachKind kind, float maxDistance, Rigidbody exceptBody = null)
        {
            VehicleAttachPoint best = null;
            float bestD = maxDistance;
            foreach (var p in s_All)
            {
                if (p == null || p.kind != kind || exceptBody != null && p.Body == exceptBody) continue;
                float d = Vector3.Distance(p.Position, position);
                if (d <= bestD) { bestD = d; best = p; }
            }
            return best;
        }

        void OnDrawGizmos()
        {
            Gizmos.color = kind == AttachKind.TowHitch ? new Color(1f, 0.6f, 0.1f) : kind == AttachKind.TowEye ? new Color(0.3f, 0.8f, 1f)
                : kind == AttachKind.WinchDrum ? new Color(1f, 0.3f, 0.3f) : new Color(0.5f, 1f, 0.4f);
            Gizmos.DrawWireSphere(transform.position, 0.09f);
            Gizmos.DrawLine(transform.position, transform.position + transform.forward * 0.25f);
        }
    }

    /// <summary>A rope that only pulls: a spring with a force cap, between two bodies or a body and a point in the world.</summary>
    [Serializable]
    public sealed class RopeLink
    {
        [Min(0.1f), Tooltip("Rope length in meters; it goes slack below this.")] public float length = 5f;
        [Min(0), Tooltip("Pull per meter of stretch, N/m.")] public float stiffness = 30000f;
        [Min(0), Tooltip("Damping of the stretch speed, N·s/m.")] public float damping = 3000f;
        [Min(0), Tooltip("Largest pull, N.")] public float maxForce = 60000f;

        public Rigidbody bodyA, bodyB;
        public Vector3 localA, localB;
        /// <summary>World anchor used when <see cref="bodyB"/> is null.</summary>
        public Vector3 worldB;

        /// <summary>The pull of the last step, N.</summary>
        public float Force { get; private set; }

        public Vector3 PointA => bodyA != null ? bodyA.transform.TransformPoint(localA) : localA;
        public Vector3 PointB => bodyB != null ? bodyB.transform.TransformPoint(localB) : worldB;
        public float Distance => Vector3.Distance(PointA, PointB);
        public float Stretch => Mathf.Max(0f, Distance - length);

        /// <summary>Applies the pull for one physics step.</summary>
        public void Step()
        {
            Force = 0f;
            if (bodyA == null) return;
            Vector3 a = PointA, b = PointB;
            Vector3 d = b - a;
            float dist = d.magnitude;
            if (dist <= length || dist < 1e-4f) return;
            Vector3 dir = d / dist;
            Vector3 va = bodyA.GetPointVelocity(a);
            Vector3 vb = bodyB != null ? bodyB.GetPointVelocity(b) : Vector3.zero;
            float closing = Vector3.Dot(vb - va, dir);
            float f = Mathf.Clamp(stiffness * (dist - length) + damping * closing, 0f, maxForce);
            Force = f;
            if (!bodyA.isKinematic) bodyA.AddForceAtPosition(dir * f, a, ForceMode.Force);
            if (bodyB != null && !bodyB.isKinematic) bodyB.AddForceAtPosition(-dir * f, b, ForceMode.Force);
        }
    }
}
