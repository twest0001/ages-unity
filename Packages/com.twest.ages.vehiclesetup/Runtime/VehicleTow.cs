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

    /// <summary>
    /// A winch: a rope from the drum that reels in or pays out. It pulls the vehicle toward an anchor in the world
    /// (a pole, a tree) or pulls another body toward the vehicle, with a pull limit.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Vehicle Setup/Vehicle Winch")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    public sealed class VehicleWinch : MonoBehaviour
    {
        [Tooltip("The drum on this vehicle. Empty: the first Winch Drum below this object.")] public VehicleAttachPoint drum;
        [Min(0), Tooltip("Largest pull, N.")] public float maxPull = 45000f;
        [Min(0), Tooltip("Reeling speed with no load, m/s.")] public float reelSpeed = 0.6f;
        [Min(1), Tooltip("Rope on the drum, m.")] public float maxLength = 30f;
        [Min(0.2f), Tooltip("The rope never reels in shorter than this.")] public float minLength = 0.8f;
        [Tooltip("Draw the rope in the game.")] public bool drawRope = true;

        readonly RopeLink _rope = new RopeLink();
        LineRenderer _line;
        float _input;

        public bool IsAttached => _rope.bodyA != null && (_rope.bodyB != null || _anchored);
        bool _anchored;
        public float Length => _rope.length;
        /// <summary>The pull of the last step, N.</summary>
        public float Pull => _rope.Force;
        public float Distance => IsAttached ? _rope.Distance : 0f;

        VehicleAttachPoint FindDrum()
        {
            foreach (var p in GetComponentsInChildren<VehicleAttachPoint>(true)) if (p.kind == AttachKind.WinchDrum) return p;
            return null;
        }

        void Configure()
        {
            _rope.stiffness = maxPull / 0.25f;
            _rope.damping = maxPull / 4f;
            _rope.maxForce = maxPull;
        }

        bool Begin()
        {
            if (drum == null) drum = FindDrum();
            if (drum == null || drum.Body == null) return false;
            _rope.bodyA = drum.Body;
            _rope.localA = drum.Body.transform.InverseTransformPoint(drum.Position);
            Configure();
            return true;
        }

        /// <summary>Hooks the rope to a point in the world: reeling in pulls the vehicle toward it.</summary>
        public bool AttachToWorld(Vector3 point)
        {
            if (!Begin()) return false;
            _rope.bodyB = null;
            _rope.worldB = point;
            _anchored = true;
            _rope.length = Mathf.Clamp(_rope.Distance, minLength, maxLength);
            return true;
        }

        /// <summary>Hooks the rope to a body (another vehicle, a fallen pole): reeling in pulls it toward the vehicle.</summary>
        public bool AttachToBody(Rigidbody target, Vector3 worldPoint)
        {
            if (target == null || !Begin()) return false;
            _rope.bodyB = target;
            _rope.localB = target.transform.InverseTransformPoint(worldPoint);
            _anchored = false;
            _rope.length = Mathf.Clamp(_rope.Distance, minLength, maxLength);
            return true;
        }

        public void Detach()
        {
            _rope.bodyA = _rope.bodyB = null;
            _anchored = false;
            _input = 0f;
            if (_line != null) _line.enabled = false;
        }

        /// <summary>Reels in (positive, up to 1) or pays out (negative) until changed.</summary>
        public void Reel(float input) => _input = Mathf.Clamp(input, -1f, 1f);

        void FixedUpdate() => Step(Time.fixedDeltaTime);

        /// <summary>One winch step: moves the rope length and applies the pull. FixedUpdate calls it; tests call it directly.</summary>
        public void Step(float dt)
        {
            if (!IsAttached) return;
            Configure();
            // The drum slows as the load rises: full speed unloaded, stalled at the pull limit.
            float load = Mathf.Clamp01(_rope.Force / Mathf.Max(1f, maxPull));
            float speed = reelSpeed * (1f - load * load);
            _rope.length = Mathf.Clamp(_rope.length - _input * speed * dt, minLength, maxLength);
            // Paying out gives rope only up to what is on the drum.
            _rope.Step();
        }

        void LateUpdate()
        {
            if (!drawRope || !IsAttached) return;
            if (_line == null)
            {
                var go = new GameObject("Winch Rope") { hideFlags = HideFlags.DontSave };
                go.transform.SetParent(transform, false);
                _line = go.AddComponent<LineRenderer>();
                _line.useWorldSpace = true;
                _line.positionCount = 2;
                var shader = Shader.Find("Universal Render Pipeline/Unlit") ?? Shader.Find("Sprites/Default");
                _line.sharedMaterial = new Material(shader) { color = new Color(0.8f, 0.8f, 0.8f) };
            }
            _line.enabled = true;
            _line.startWidth = _line.endWidth = 0.025f;
            _line.SetPosition(0, _rope.PointA);
            _line.SetPosition(1, _rope.PointB);
        }
    }
}
