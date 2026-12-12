// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Water
{
    /// <summary>What a flow volume reports at a point.</summary>
    public struct FlowSample
    {
        /// <summary>World height of the water surface.</summary>
        public float surfaceHeight;
        /// <summary>How far the point is below the surface, in meters (0 at or above it).</summary>
        public float depth;
        /// <summary>Depth of the water from the floor of the volume to the surface, in meters.</summary>
        public float waterDepth;
        /// <summary>The current at the point, in m/s (world space, horizontal).</summary>
        public Vector3 flow;
        /// <summary>The volume that gave the sample.</summary>
        public AgesFlowVolume volume;
    }

    /// <summary>
    /// Water that needs no native library: a basin with a flat surface at a level you set, a current, and buoyancy
    /// and drag on the Rigidbodies in it. Animate <see cref="level"/> for a rising flood. Characters, AI and effects
    /// read it with <see cref="SampleAll"/>; Water Query uses it where no water body covers the point.
    /// The object's position is the middle of the basin floor; only its yaw counts, and its scale is ignored.
    /// </summary>
    [ExecuteAlways, AddComponentMenu("AGES/Water/Flow Volume")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesFlowVolume : MonoBehaviour
    {
        public enum Shape { Box, Ellipse }

        static readonly List<AgesFlowVolume> s_Active = new List<AgesFlowVolume>();

        /// <summary>The enabled flow volumes.</summary>
        public static IReadOnlyList<AgesFlowVolume> Active => s_Active;

        [Tooltip("Outline of the basin seen from above: a box, or an ellipse that fits inside the box.")]
        public Shape shape = Shape.Box;
        [Tooltip("Width (x), greatest water depth (y) and length (z) of the basin, in meters.")]
        public Vector3 size = new Vector3(20f, 2f, 20f);
        [Range(0f, 1f), Tooltip("How full the basin is: the surface sits at this share of the height.")]
        public float level = 0.5f;
        [Tooltip("The current at the middle of the basin, in m/s, in the object's space (z is forward). Only the horizontal part is used.")]
        public Vector3 flow = new Vector3(0f, 0f, 1f);
        [Range(0f, 1f), Tooltip("The current at the edge of the basin, as a share of the current at the middle.")]
        public float edgeFlow = 0.5f;

        [Header("Bodies")]
        [Tooltip("Push loose (non-kinematic) Rigidbodies: buoyancy, the current and water drag. Turn it off where another machine owns the physics, such as on network clients.")]
        public bool pushBodies = true;
        [Min(0f), Tooltip("Density of the water, kg/m³. Fresh water is 1000, sea water 1025.")]
        public float density = 1000f;
        [Range(0.05f, 1f), Tooltip("Share of a body's bounding box that displaces water. A solid box is 1; most props are about 0.5.")]
        public float fill = 0.5f;
        [Min(0f), Tooltip("How fast a submerged body takes up the current, per second.")]
        public float currentDrag = 2f;
        [Min(0f), Tooltip("Damping of a submerged body's up and down motion, per second.")]
        public float verticalDrag = 3f;
        [Min(0f), Tooltip("Damping of a submerged body's spin, per second.")]
        public float angularDrag = 1f;
        [Tooltip("Layers whose bodies the water moves.")]
        public LayerMask layers = ~0;

        readonly Collider[] m_Hits = new Collider[256];
        readonly Dictionary<Rigidbody, Bounds> m_Bodies = new Dictionary<Rigidbody, Bounds>();

        void OnEnable() => s_Active.Add(this);
        void OnDisable() => s_Active.Remove(this);

        Quaternion Yaw => Quaternion.Euler(0f, transform.eulerAngles.y, 0f);

        /// <summary>World height of the surface.</summary>
        public float SurfaceHeight => transform.position.y + Mathf.Max(size.y, 0f) * Mathf.Clamp01(level);

        /// <summary>The water at a point, if the point is inside the basin's outline and below its surface.</summary>
        public bool Sample(Vector3 position, out FlowSample sample)
        {
            sample = default;
            float waterDepth = Mathf.Max(size.y, 0f) * Mathf.Clamp01(level);
            if (!(waterDepth > 0f)) return false;
            float floor = transform.position.y, surface = floor + waterDepth;
            if (position.y > surface || position.y < floor) return false;
            Vector3 local = Quaternion.Inverse(Yaw) * (position - transform.position);
            float u = size.x > 0f ? local.x / (size.x * 0.5f) : 2f;
            float v = size.z > 0f ? local.z / (size.z * 0.5f) : 2f;
            float edge = shape == Shape.Ellipse ? Mathf.Sqrt(u * u + v * v) : Mathf.Max(Mathf.Abs(u), Mathf.Abs(v));
            if (edge > 1f) return false;
            Vector3 current = flow;
            current.y = 0f;
            sample.surfaceHeight = surface;
            sample.depth = surface - position.y;
            sample.waterDepth = waterDepth;
            sample.flow = Yaw * current * Mathf.Lerp(1f, edgeFlow, edge);
            sample.volume = this;
            return true;
        }

        /// <summary>The water at a point over every enabled volume; the highest surface wins where they overlap.</summary>
        public static bool SampleAll(Vector3 position, out FlowSample sample)
        {
            sample = default;
            bool found = false;
            for (int i = 0; i < s_Active.Count; i++)
            {
                if (!s_Active[i].Sample(position, out var s)) continue;
                if (found && s.surfaceHeight <= sample.surfaceHeight) continue;
                sample = s;
                found = true;
            }
            return found;
        }

        void FixedUpdate()
        {
            if (pushBodies && Application.isPlaying) PushBodies(Time.fixedDeltaTime);
        }

        /// <summary>
        /// Applies one physics step of buoyancy, current and drag. FixedUpdate does this in Play mode when
        /// <see cref="pushBodies"/> is on; call it yourself when you step physics by hand.
        /// </summary>
        public void PushBodies(float deltaTime)
        {
            float waterDepth = Mathf.Max(size.y, 0f) * Mathf.Clamp01(level);
            if (!(waterDepth > 0f) || !(deltaTime > 0f)) return;
            float surface = SurfaceHeight;
            var centre = transform.position + Vector3.up * (waterDepth * 0.5f);
            var half = new Vector3(Mathf.Max(size.x, 0f) * 0.5f, waterDepth * 0.5f, Mathf.Max(size.z, 0f) * 0.5f);
            int count = Physics.OverlapBoxNonAlloc(centre, half, m_Hits, Yaw, layers, QueryTriggerInteraction.Ignore);
            m_Bodies.Clear();
            for (int i = 0; i < count; i++)
            {
                var body = m_Hits[i].attachedRigidbody;
                if (body == null || body.isKinematic) continue;
                var b = m_Hits[i].bounds;
                if (m_Bodies.TryGetValue(body, out var all)) { all.Encapsulate(b); b = all; }
                m_Bodies[body] = b;
            }
            float g = -Physics.gravity.y;
            foreach (var pair in m_Bodies)
            {
                var body = pair.Key;
                var b = pair.Value;
                float tall = Mathf.Max(b.size.y, 1e-3f);
                float wet = Mathf.Clamp01((surface - b.min.y) / tall);
                if (!(wet > 0f)) continue;
                var probe = new Vector3(b.center.x, Mathf.Clamp(b.center.y, transform.position.y, surface), b.center.z);
                if (!Sample(probe, out var s)) continue; // outside an ellipse, in the box's corner
                // Buoyancy acts at the middle of the part under water, which rights a floating body.
                float volume = b.size.x * b.size.y * b.size.z * fill;
                float wetTop = Mathf.Min(surface, b.max.y);
                var at = new Vector3(b.center.x, (b.min.y + wetTop) * 0.5f, b.center.z);
                body.AddForceAtPosition(Vector3.up * (density * volume * wet * g), at, ForceMode.Force);

                Vector3 v = body.linearVelocity;
                Vector3 across = new Vector3(s.flow.x - v.x, 0f, s.flow.z - v.z);
                Vector3 accel = across * (currentDrag * wet) - Vector3.up * (v.y * verticalDrag * wet);
                body.AddForce(Limit(accel, v, s.flow, deltaTime), ForceMode.Acceleration);
                body.AddTorque(-body.angularVelocity * Mathf.Min(angularDrag * wet, 1f / deltaTime), ForceMode.Acceleration);
                if (body.IsSleeping()) body.WakeUp();
            }
        }

        // Drag never overshoots in one step: a body cannot pass the current's speed or reverse its rise.
        static Vector3 Limit(Vector3 accel, Vector3 velocity, Vector3 current, float dt)
        {
            float maxX = Mathf.Abs(current.x - velocity.x) / dt, maxZ = Mathf.Abs(current.z - velocity.z) / dt;
            float maxY = Mathf.Abs(velocity.y) / dt;
            return new Vector3(Mathf.Clamp(accel.x, -maxX, maxX), Mathf.Clamp(accel.y, -maxY, maxY), Mathf.Clamp(accel.z, -maxZ, maxZ));
        }

        void OnDrawGizmosSelected()
        {
            var m = Gizmos.matrix;
            Gizmos.matrix = Matrix4x4.TRS(transform.position, Yaw, Vector3.one);
            float waterDepth = Mathf.Max(size.y, 0f) * Mathf.Clamp01(level);
            Gizmos.color = new Color(0.3f, 0.6f, 1f, 0.8f);
            Gizmos.DrawWireCube(new Vector3(0f, size.y * 0.5f, 0f), size);
            Gizmos.color = new Color(0.3f, 0.6f, 1f, 0.25f);
            Gizmos.DrawCube(new Vector3(0f, waterDepth * 0.5f, 0f), new Vector3(size.x, waterDepth, size.z));
            Gizmos.color = Color.cyan;
            var f = new Vector3(flow.x, 0f, flow.z);
            Gizmos.DrawLine(new Vector3(0f, waterDepth, 0f), new Vector3(0f, waterDepth, 0f) + f);
            Gizmos.matrix = m;
        }
    }
}
