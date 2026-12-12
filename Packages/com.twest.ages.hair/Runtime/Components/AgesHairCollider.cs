// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Hair.Components
{
    using AgesHairCollider_Native = Ages.Hair.AgesHairCollider;

    /// <summary>A sphere, capsule or box that hair collides with.</summary>
    [AddComponentMenu("AGES/Hair/Hair Collider")]
    [ExecuteAlways]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.hair/Editor/Icons/AgesHairComponent.png")]
    public sealed class AgesHairCollider : MonoBehaviour
    {
        public enum Shape { Sphere = 1, Capsule = 2, Box = 3 }

        [Tooltip("Shape of the collider: sphere, capsule, or box.")]
        public Shape shape = Shape.Sphere;
        [Tooltip("Center of the shape in the local space of this transform, in meters.")]
        public Vector3 center;
        [Min(0f)] public float radius = 0.1f;
        [Tooltip("Capsule: length between the cap centers along local Y.")]
        [Min(0f)] public float height = 0.2f;
        [Tooltip("Box: half size along each local axis, in meters.")]
        public Vector3 halfExtents = new Vector3(0.1f, 0.1f, 0.1f);

        internal static readonly List<AgesHairCollider> Active = new List<AgesHairCollider>();

        Vector3 _lastPosition;
        Quaternion _lastRotation;

        void OnEnable()
        {
            Active.Add(this);
            _lastPosition = transform.position;
            _lastRotation = transform.rotation;
        }

        void OnDisable() => Active.Remove(this);

        static AgesVec3 V(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        internal AgesHairCollider_Native ToNative(float dt)
        {
            var t = transform;
            float scale = Mathf.Abs(t.lossyScale.x);
            Vector3 c = t.TransformPoint(center);
            var n = new AgesHairCollider_Native { type = (int)shape, radius = radius * scale, a = V(c), b = V(c) };
            Quaternion q = t.rotation;
            n.rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
            if (shape == Shape.Capsule)
            {
                Vector3 half = t.up * (0.5f * height * scale);
                n.a = V(c - half);
                n.b = V(c + half);
            }
            else if (shape == Shape.Box)
                n.b = V(halfExtents * scale);

            if (dt > 0f)
            {
                n.linear_velocity = V((t.position - _lastPosition) / dt);
                (q * Quaternion.Inverse(_lastRotation)).ToAngleAxis(out float angle, out Vector3 axis);
                if (angle > 180f) angle -= 360f;
                if (!float.IsInfinity(axis.x)) n.angular_velocity = V(axis * (angle * Mathf.Deg2Rad / dt));
            }
            _lastPosition = t.position;
            _lastRotation = q;
            return n;
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.3f, 0.8f, 1f, 0.8f);
            Gizmos.matrix = transform.localToWorldMatrix;
            if (shape == Shape.Box) Gizmos.DrawWireCube(center, halfExtents * 2f);
            else if (shape == Shape.Sphere) Gizmos.DrawWireSphere(center, radius);
            else
            {
                Vector3 half = Vector3.up * (0.5f * height);
                Gizmos.DrawWireSphere(center - half, radius);
                Gizmos.DrawWireSphere(center + half, radius);
            }
        }
    }
}
