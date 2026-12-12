// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>
    /// A tow rope from this vehicle's hitch to the recovery eye of another vehicle (or anything with a Tow Eye).
    /// The rope only pulls, with a force cap, so a stuck vehicle comes out and a snatch does not break the physics.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Vehicle Setup/Vehicle Tow")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    public sealed class VehicleTow : MonoBehaviour
    {
        [Tooltip("The hitch on this vehicle. Empty: the first Tow Hitch below this object.")] public VehicleAttachPoint hitch;
        [Tooltip("Rope length, stiffness and strength.")] public RopeLink rope = new RopeLink { length = 4f, stiffness = 40000f, damping = 4000f, maxForce = 80000f };
        [Min(0), Tooltip("Attach to an eye within this distance of the hitch when asked without a target.")] public float reach = 6f;
        [Tooltip("Draw the rope in the game.")] public bool drawRope = true;
        [Min(0.005f)] public float ropeWidth = 0.04f;

        LineRenderer _line;

        public bool IsAttached => rope.bodyB != null;
        public VehicleAttachPoint Eye { get; private set; }

        /// <summary>Hooks the rope onto an eye. The rope is cut to the current distance plus a little slack when it is longer than <see cref="RopeLink.length"/>.</summary>
        public bool Attach(VehicleAttachPoint eye)
        {
            if (hitch == null) hitch = FindHitch();
            if (hitch == null || eye == null || hitch.Body == null || eye.Body == null || eye.Body == hitch.Body) return false;
            rope.bodyA = hitch.Body;
            rope.localA = hitch.Body.transform.InverseTransformPoint(hitch.Position);
            rope.bodyB = eye.Body;
            rope.localB = eye.Body.transform.InverseTransformPoint(eye.Position);
            Eye = eye;
            rope.length = Mathf.Max(rope.length, rope.Distance + 0.1f);
            return true;
        }

        /// <summary>Hooks onto the nearest Tow Eye within <see cref="reach"/>.</summary>
        public bool AttachNearest()
        {
            if (hitch == null) hitch = FindHitch();
            if (hitch == null) return false;
            var eye = VehicleAttachPoint.Nearest(hitch.Position, AttachKind.TowEye, reach, hitch.Body);
            return Attach(eye);
        }

        public void Detach()
        {
            rope.bodyA = rope.bodyB = null;
            Eye = null;
            if (_line != null) _line.enabled = false;
        }

        VehicleAttachPoint FindHitch()
        {
            foreach (var p in GetComponentsInChildren<VehicleAttachPoint>(true)) if (p.kind == AttachKind.TowHitch) return p;
            return null;
        }

        void FixedUpdate()
        {
            if (!IsAttached) return;
            rope.Step();
            // A pull beyond the point's rating lets go.
            if (Eye != null && rope.Force > Eye.maxLoad * 1000f * 1.5f) Detach();
        }

        void LateUpdate()
        {
            if (!drawRope || !IsAttached) return;
            if (_line == null)
            {
                var go = new GameObject("Tow Rope") { hideFlags = HideFlags.DontSave };
                go.transform.SetParent(transform, false);
                _line = go.AddComponent<LineRenderer>();
                _line.useWorldSpace = true;
                _line.positionCount = 2;
                _line.numCapVertices = 2;
                var shader = Shader.Find("Universal Render Pipeline/Unlit") ?? Shader.Find("Sprites/Default");
                _line.sharedMaterial = new Material(shader) { color = new Color(0.12f, 0.1f, 0.08f) };
                if (_line.sharedMaterial.HasProperty("_BaseColor")) _line.sharedMaterial.SetColor("_BaseColor", new Color(0.12f, 0.1f, 0.08f));
            }
            _line.enabled = true;
            _line.startWidth = _line.endWidth = ropeWidth;
            _line.SetPosition(0, rope.PointA);
            _line.SetPosition(1, rope.PointB);
        }

        void OnDrawGizmosSelected()
        {
            if (!IsAttached) return;
            Gizmos.color = Color.yellow;
            Gizmos.DrawLine(rope.PointA, rope.PointB);
        }
    }
}
