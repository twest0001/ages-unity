// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>
    /// A tornado-like vortex. Air swirls round the object's up axis, flows in towards it and rises near it.
    /// Characters feel it through CharacterWind (Ages.CharacterSetup), and any code can read <see cref="Velocity"/>
    /// or <see cref="Sample"/>. Loose Rigidbodies in reach are dragged towards the air's velocity: light things are
    /// pulled in, spun round and lifted, while heavy ones only slide. It is plain C# and needs no Wind World.
    /// </summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Vortex")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public sealed class WindVortex : MonoBehaviour
    {
        static readonly List<WindVortex> s_Active = new List<WindVortex>();

        /// <summary>The enabled vortices.</summary>
        public static IReadOnlyList<WindVortex> Active => s_Active;

        [Min(0f), Tooltip("Scales every speed. Animate it to spin the vortex up and down.")]
        public float strength = 1f;
        [Min(0.1f), Tooltip("Radius of the fastest wind, in meters. Inside it the air turns like a solid wheel; outside, the speed falls off with distance.")]
        public float coreRadius = 6f;
        [Min(0.1f), Tooltip("Reach in meters. The wind fades to nothing over the outer third.")]
        public float radius = 40f;
        [Min(0.1f), Tooltip("Height of the funnel above the object, in meters. There is no wind below the object or above this height.")]
        public float height = 60f;
        [Min(0f), Tooltip("Swirl speed at the core radius, in m/s.")]
        public float swirlSpeed = 45f;
        [Tooltip("Turn direction seen from above. Most tornadoes north of the equator turn counter-clockwise.")]
        public bool counterClockwise = true;
        [Min(0f), Tooltip("Speed of the air flowing in towards the axis at the core radius, in m/s. This is the suction.")]
        public float inflowSpeed = 12f;
        [Min(0f), Tooltip("Speed of the air rising at the axis, in m/s. It fades out at twice the core radius.")]
        public float updraftSpeed = 20f;

        [Header("Bodies")]
        [Tooltip("Drag loose (non-kinematic) Rigidbodies towards the air's velocity. Turn it off where another machine owns the physics, such as on network clients.")]
        public bool pushBodies = true;
        [Min(0f), Tooltip("How fast a body of the reference mass takes up the air's velocity, per second. Lighter bodies follow faster, heavier ones slower.")]
        public float drag = 1.5f;
        [Min(0.001f), Tooltip("Mass, in kg, that responds at exactly the drag rate.")]
        public float referenceMass = 100f;
        [Min(0f), Tooltip("Cap on how many times faster than the reference mass a light body may respond.")]
        public float maxResponse = 3f;
        [Tooltip("Layers whose bodies the vortex moves.")]
        public LayerMask layers = ~0;

        readonly Collider[] m_Hits = new Collider[256];
        readonly HashSet<Rigidbody> m_Seen = new HashSet<Rigidbody>();

        void OnEnable() => s_Active.Add(this);
        void OnDisable() => s_Active.Remove(this);

        /// <summary>The summed air velocity (m/s) of every enabled vortex at a position.</summary>
        public static Vector3 Sample(Vector3 position)
        {
            Vector3 v = Vector3.zero;
            for (int i = 0; i < s_Active.Count; i++) v += s_Active[i].Velocity(position);
            return v;
        }

        /// <summary>This vortex's air velocity (m/s) at a position.</summary>
        public Vector3 Velocity(Vector3 position)
        {
            if (!(strength > 0f)) return Vector3.zero;
            Vector3 up = transform.up;
            Vector3 d = position - transform.position;
            float h = Vector3.Dot(d, up);
            if (h < 0f || h > height) return Vector3.zero;
            Vector3 radial = d - up * h;
            float r = radial.magnitude;
            if (r >= radius) return Vector3.zero;

            float core = Mathf.Min(coreRadius, radius);
            float fade = strength * Smooth((radius - r) / (radius / 3f)) * Smooth((height - h) / (height * 0.2f));
            float lift = updraftSpeed * Smooth(1f - r / (2f * core));
            if (r < 1e-4f) return up * (lift * fade);

            // A Rankine vortex: solid-body turning inside the core, speed falling as 1/r outside.
            float profile = r <= core ? r / core : core / r;
            Vector3 n = radial / r;
            Vector3 t = counterClockwise ? Vector3.Cross(n, up) : Vector3.Cross(up, n);
            return (t * (swirlSpeed * profile) - n * (inflowSpeed * profile) + up * lift) * fade;
        }

        void FixedUpdate()
        {
            if (pushBodies && Application.isPlaying) PushBodies();
        }

        /// <summary>
        /// Applies one physics step of drag to the bodies in reach. FixedUpdate does this in Play mode when
        /// <see cref="pushBodies"/> is on; call it yourself when you step physics by hand.
        /// </summary>
        public void PushBodies()
        {
            if (!(strength > 0f) || !(drag > 0f)) return;
            // The box round the funnel's cylinder; Velocity is zero in its corners.
            var centre = transform.position + transform.up * (height * 0.5f);
            var half = new Vector3(radius, height * 0.5f, radius);
            int count = Physics.OverlapBoxNonAlloc(centre, half, m_Hits, transform.rotation, layers, QueryTriggerInteraction.Ignore);
            m_Seen.Clear();
            for (int i = 0; i < count; i++)
            {
                var body = m_Hits[i].attachedRigidbody;
                if (body == null || body.isKinematic || !m_Seen.Add(body)) continue;
                Vector3 air = Velocity(body.worldCenterOfMass);
                if (air.sqrMagnitude < 1e-6f) continue;
                float rate = drag * Mathf.Min(maxResponse, referenceMass / Mathf.Max(body.mass, 1e-3f));
                body.AddForce((air - body.linearVelocity) * rate, ForceMode.Acceleration);
                if (body.IsSleeping()) body.WakeUp();
            }
        }

        static float Smooth(float x)
        {
            x = Mathf.Clamp01(x);
            return x * x * (3f - 2f * x);
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.5f, 0.8f, 1f, 0.8f);
            var m = Gizmos.matrix;
            Gizmos.matrix = Matrix4x4.TRS(transform.position, transform.rotation, Vector3.one);
            for (int ring = 0; ring < 2; ring++)
            {
                float y = ring * height;
                Circle(y, Mathf.Min(coreRadius, radius));
                Circle(y, radius);
            }
            Gizmos.matrix = m;
        }

        static void Circle(float y, float r)
        {
            const int Segments = 48;
            Vector3 prev = new Vector3(r, y, 0f);
            for (int i = 1; i <= Segments; i++)
            {
                float a = i * Mathf.PI * 2f / Segments;
                var next = new Vector3(Mathf.Cos(a) * r, y, Mathf.Sin(a) * r);
                Gizmos.DrawLine(prev, next);
                prev = next;
            }
        }
    }
}
