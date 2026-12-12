// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>A stabiliser leg that folds out to the ground.</summary>
    [Serializable]
    public sealed class Outrigger
    {
        public Transform leg;
        [Tooltip("How far the leg moves from its folded place when it is out, in the leg's parent space.")] public Vector3 deployOffset = new Vector3(0f, -0.4f, 0f);
        [Tooltip("The leg turns by this much when out (degrees, in the leg's own space).")] public Vector3 deployEuler;
        [NonSerialized] public Vector3 restPosition;
        [NonSerialized] public Quaternion restRotation;
        [NonSerialized] public bool captured;
    }

    /// <summary>
    /// The boom and basket of a bucket truck: the turret turns, the lower and upper boom pitch, the boom extends, and the
    /// basket stays level. The boom only works with the outriggers down and the truck level enough. Drive it with
    /// <see cref="SetInput"/>; the people in the basket ride in the seat the setup adds to it.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Vehicle Setup/Bucket Boom")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    public sealed class BucketBoom : MonoBehaviour
    {
        [Header("Parts")]
        [Tooltip("Turns about the vertical axis.")] public Transform turret;
        [Tooltip("Pitches up and down; the first boom section.")] public Transform lowerBoom;
        [Tooltip("Pitches at the end of the lower boom; the second section.")] public Transform upperBoom;
        [Tooltip("Slides out along the boom. Optional.")] public Transform telescope;
        [Tooltip("The basket. It stays level.")] public Transform basket;

        [Header("Axes (in each part's own space)")]
        public Vector3 turretAxis = Vector3.up;
        public Vector3 lowerAxis = Vector3.right;
        public Vector3 upperAxis = Vector3.right;
        public Vector3 telescopeAxis = Vector3.forward;

        [Header("Limits")]
        [Tooltip("Turn range of the turret in degrees; -180 to 180 turns all the way.")] public Vector2 yawRange = new Vector2(-180f, 180f);
        [Tooltip("Lower boom pitch range in degrees; positive raises it.")] public Vector2 lowerRange = new Vector2(-5f, 75f);
        [Tooltip("Upper boom pitch range in degrees; positive raises it.")] public Vector2 upperRange = new Vector2(-40f, 70f);
        [Tooltip("Telescope travel in meters.")] public Vector2 extendRange = new Vector2(0f, 2.5f);
        [Min(0), Tooltip("Degrees per second at full input.")] public float yawSpeed = 18f, lowerSpeed = 14f, upperSpeed = 18f;
        [Min(0), Tooltip("Meters per second at full input.")] public float extendSpeed = 0.5f;

        [Header("Basket")]
        public bool levelBasket = true;
        [Min(0), Tooltip("How fast the basket levels itself, degrees per second.")] public float levelSpeed = 240f;

        [Header("Safety")]
        [Tooltip("The boom only moves with the outriggers down.")] public bool requireOutriggers = true;
        public List<Outrigger> outriggers = new List<Outrigger>();
        [Min(0.1f), Tooltip("Seconds the outriggers take to go down.")] public float outriggerTime = 2.5f;
        [Min(0), Tooltip("The boom locks when the truck leans more than this many degrees.")] public float maxTilt = 8f;
        [Min(0), Tooltip("The boom locks when the truck moves faster than this (m/s).")] public float maxTruckSpeed = 0.7f;

        [Header("State")]
        public float yaw, lower, upper, extend;
        [Range(0, 1)] public float outriggerAmount;

        float _inYaw, _inLower, _inUpper, _inExtend;
        bool _outriggersWanted;
        bool _captured;
        Quaternion _turretRest, _lowerRest, _upperRest;
        Vector3 _telescopeRest;
        Rigidbody _body;

        /// <summary>The turret, boom and basket are all set.</summary>
        public bool HasParts => turret != null && lowerBoom != null && upperBoom != null && basket != null;
        public bool OutriggersDown => outriggers.Count == 0 || outriggerAmount >= 0.99f;
        /// <summary>The boom can move now: outriggers down, the truck level and still.</summary>
        public bool CanOperate
        {
            get
            {
                if (!HasParts) return false;
                if (requireOutriggers && !OutriggersDown) return false;
                if (Vector3.Angle(transform.up, Vector3.up) > maxTilt) return false;
                if (_body == null) _body = GetComponentInParent<Rigidbody>();
                return _body == null || _body.linearVelocity.magnitude <= maxTruckSpeed;
            }
        }
        /// <summary>The reason the boom does not move, or an empty string.</summary>
        public string LockReason
        {
            get
            {
                if (!HasParts) return "The boom parts are not set.";
                if (requireOutriggers && !OutriggersDown) return "Lower the outriggers first.";
                if (Vector3.Angle(transform.up, Vector3.up) > maxTilt) return "The truck is leaning too far.";
                if (_body == null) _body = GetComponentInParent<Rigidbody>();
                if (_body != null && _body.linearVelocity.magnitude > maxTruckSpeed) return "The truck is moving.";
                return string.Empty;
            }
        }
        public float BasketHeight => basket != null ? basket.position.y : 0f;
        /// <summary>Distance from the turret to the basket on the ground plane, meters.</summary>
        public float Reach => basket != null && turret != null ? Vector3.ProjectOnPlane(basket.position - turret.position, Vector3.up).magnitude : 0f;

        void Awake() => Capture();

        /// <summary>Remembers the folded pose of every part. Runs by itself; the setup calls it after wiring the parts.</summary>
        public void Capture()
        {
            if (!HasParts) return;
            _turretRest = turret.localRotation;
            _lowerRest = lowerBoom.localRotation;
            _upperRest = upperBoom.localRotation;
            if (telescope != null) _telescopeRest = telescope.localPosition;
            foreach (var o in outriggers)
                if (o != null && o.leg != null) { o.restPosition = o.leg.localPosition; o.restRotation = o.leg.localRotation; o.captured = true; }
            _captured = true;
        }

        /// <summary>Boom controls, each -1..1: turn, lower boom, upper boom, extend.</summary>
        public void SetInput(float yawInput, float lowerInput, float upperInput, float extendInput)
        {
            _inYaw = Mathf.Clamp(yawInput, -1f, 1f);
            _inLower = Mathf.Clamp(lowerInput, -1f, 1f);
            _inUpper = Mathf.Clamp(upperInput, -1f, 1f);
            _inExtend = Mathf.Clamp(extendInput, -1f, 1f);
        }

        /// <summary>Puts the outriggers down or back up.</summary>
        public void SetOutriggers(bool down) => _outriggersWanted = down;

        /// <summary>Folds the boom back to its travelling pose (all angles to zero) over time; the truck can drive once it is.</summary>
        public void Stow() => SetInput(0f, 0f, 0f, 0f);

        void Update() => Tick(Time.deltaTime);

        /// <summary>Advances the boom, outriggers and basket by <paramref name="dt"/> seconds. Update calls it; tests call it directly.</summary>
        public void Tick(float dt)
        {
            if (!_captured) Capture();
            if (!_captured) return;
            outriggerAmount = Mathf.MoveTowards(outriggerAmount, _outriggersWanted ? 1f : 0f, dt / Mathf.Max(0.1f, outriggerTime));
            foreach (var o in outriggers)
            {
                if (o == null || o.leg == null || !o.captured) continue;
                o.leg.localPosition = o.restPosition + o.deployOffset * outriggerAmount;
                o.leg.localRotation = o.restRotation * Quaternion.Euler(o.deployEuler * outriggerAmount);
            }
            if (CanOperate)
            {
                bool turnsAll = yawRange.y - yawRange.x >= 359f;
                yaw += _inYaw * yawSpeed * dt;
                yaw = turnsAll ? Mathf.Repeat(yaw + 180f, 360f) - 180f : Mathf.Clamp(yaw, yawRange.x, yawRange.y);
                lower = Mathf.Clamp(lower + _inLower * lowerSpeed * dt, lowerRange.x, lowerRange.y);
                upper = Mathf.Clamp(upper + _inUpper * upperSpeed * dt, upperRange.x, upperRange.y);
                extend = Mathf.Clamp(extend + _inExtend * extendSpeed * dt, extendRange.x, extendRange.y);
            }
            turret.localRotation = _turretRest * Quaternion.AngleAxis(yaw, turretAxis);
            lowerBoom.localRotation = _lowerRest * Quaternion.AngleAxis(lower, lowerAxis);
            upperBoom.localRotation = _upperRest * Quaternion.AngleAxis(upper, upperAxis);
            if (telescope != null) telescope.localPosition = _telescopeRest + telescopeAxis.normalized * extend;
            if (levelBasket && basket != null)
            {
                var target = Quaternion.FromToRotation(basket.up, Vector3.up) * basket.rotation;
                basket.rotation = Quaternion.RotateTowards(basket.rotation, target, Mathf.Max(levelSpeed * dt, 0.01f));
            }
        }

        /// <summary>
        /// Finds each part's rotation axis from the model: the axis (of the six local directions) that raises the basket
        /// for the boom sections and turns about the vertical for the turret. Call it with the boom folded.
        /// </summary>
        public bool Calibrate()
        {
            if (!HasParts) return false;
            turretAxis = BestAxis(turret, requireVertical: true);
            lowerAxis = BestAxis(lowerBoom, requireVertical: false);
            upperAxis = BestAxis(upperBoom, requireVertical: false);
            if (telescope != null)
            {
                Vector3 along = (basket.position - telescope.position).normalized;
                if (along.sqrMagnitude < 0.5f) along = telescope.forward;
                telescopeAxis = BestLocalAxisAlong(telescope, along);
            }
            Capture();
            return true;
        }

        static readonly Vector3[] s_Axes = { Vector3.right, Vector3.left, Vector3.up, Vector3.down, Vector3.forward, Vector3.back };

        Vector3 BestAxis(Transform part, bool requireVertical)
        {
            Vector3 best = requireVertical ? Vector3.up : Vector3.right;
            float bestScore = float.NegativeInfinity;
            Vector3 tip = basket.position;
            Vector3 pivot = part.position;
            foreach (var a in s_Axes)
            {
                Vector3 world = part.TransformDirection(a).normalized;
                float vertical = Mathf.Abs(Vector3.Dot(world, Vector3.up));
                float score;
                if (requireVertical)
                {
                    // the turret's axis is the one most vertical, pointing up
                    score = Vector3.Dot(world, Vector3.up);
                }
                else
                {
                    if (vertical > 0.35f) continue; // a pitch axis is horizontal
                    Vector3 moved = pivot + Quaternion.AngleAxis(10f, world) * (tip - pivot);
                    score = moved.y - tip.y;
                }
                if (score > bestScore) { bestScore = score; best = a; }
            }
            return best;
        }

        static Vector3 BestLocalAxisAlong(Transform t, Vector3 worldDir)
        {
            Vector3 best = Vector3.forward;
            float bestDot = float.NegativeInfinity;
            foreach (var a in s_Axes)
            {
                float d = Vector3.Dot(t.TransformDirection(a).normalized, worldDir);
                if (d > bestDot) { bestDot = d; best = a; }
            }
            return best;
        }

        void OnDrawGizmosSelected()
        {
            if (!HasParts) return;
            Gizmos.color = new Color(1f, 0.7f, 0.1f);
            Gizmos.DrawLine(turret.position, lowerBoom.position);
            Gizmos.DrawLine(lowerBoom.position, upperBoom.position);
            Gizmos.DrawLine(upperBoom.position, basket.position);
            Gizmos.DrawWireCube(basket.position, new Vector3(0.9f, 0.9f, 0.9f));
        }
    }
}
