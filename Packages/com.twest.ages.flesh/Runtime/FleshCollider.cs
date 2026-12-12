// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Flesh
{
    public enum FleshColliderType
    {
        Sphere = AgesFleshH.AGES_FLESH_COLLIDER_SPHERE,
        Capsule = AgesFleshH.AGES_FLESH_COLLIDER_CAPSULE,
        Box = AgesFleshH.AGES_FLESH_COLLIDER_BOX,
        Plane = AgesFleshH.AGES_FLESH_COLLIDER_PLANE,
    }

    /// <summary>A shape that flesh bodies collide with. A plane pushes along this transform's up axis.</summary>
    [AddComponentMenu("AGES/Flesh/Flesh Collider")]
    [HelpURL("Packages/com.twest.ages.flesh/Documentation~/index.md")]
    [UnityEngine.Icon("Packages/com.twest.ages.flesh/Editor/Icons/AgesFleshComponent.png")]
    public sealed class FleshCollider : MonoBehaviour
    {
        [Tooltip("Shape of the collider: sphere, capsule, box, or plane.")]
        public FleshColliderType type = FleshColliderType.Capsule;
        [Tooltip("Center of the shape in the local space of this transform, in meters.")]
        public Vector3 center;
        [Min(0f)] public float radius = 0.1f;
        [Min(0f), Tooltip("Capsule: distance between the two end points, along the local Y axis.")]
        public float height = 0.3f;
        [Tooltip("Box: full size along each local axis, in meters.")]
        public Vector3 size = new Vector3(0.2f, 0.2f, 0.2f);

        public void Segment(out Vector3 a, out Vector3 b)
        {
            a = center + Vector3.up * (height * 0.5f);
            b = center - Vector3.up * (height * 0.5f);
        }

        /// <summary>The shape in world space, as the library takes it.</summary>
        public AgesFleshCollider ToNative()
        {
            var t = transform;
            var s = t.lossyScale;
            float uniform = Mathf.Max(Mathf.Abs(s.x), Mathf.Max(Mathf.Abs(s.y), Mathf.Abs(s.z)));
            var q = t.rotation;
            var c = new AgesFleshCollider
            {
                type = (int)type,
                rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
            };
            switch (type)
            {
                case FleshColliderType.Sphere:
                    c.p0 = FleshCook.Vec(t.TransformPoint(center));
                    c.radius0 = radius * uniform;
                    break;
                case FleshColliderType.Capsule:
                    Segment(out var a, out var b);
                    c.p0 = FleshCook.Vec(t.TransformPoint(a));
                    c.p1 = FleshCook.Vec(t.TransformPoint(b));
                    c.radius0 = c.radius1 = radius * uniform;
                    break;
                case FleshColliderType.Box:
                    c.p0 = FleshCook.Vec(t.TransformPoint(center));
                    c.half_extents = FleshCook.Vec(Vector3.Scale(size * 0.5f, new Vector3(Mathf.Abs(s.x), Mathf.Abs(s.y), Mathf.Abs(s.z))));
                    break;
                default:
                    c.p0 = FleshCook.Vec(t.TransformPoint(center));
                    c.p1 = FleshCook.Vec(t.up);
                    break;
            }
            return c;
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.4f, 0.9f, 0.6f);
            Gizmos.matrix = transform.localToWorldMatrix;
            switch (type)
            {
                case FleshColliderType.Sphere: Gizmos.DrawWireSphere(center, radius); break;
                case FleshColliderType.Capsule:
                    Segment(out var a, out var b);
                    Gizmos.DrawWireSphere(a, radius);
                    Gizmos.DrawWireSphere(b, radius);
                    foreach (var d in new[] { Vector3.right, Vector3.left, Vector3.forward, Vector3.back })
                        Gizmos.DrawLine(a + d * radius, b + d * radius);
                    break;
                case FleshColliderType.Box: Gizmos.DrawWireCube(center, size); break;
                default:
                    Gizmos.DrawWireCube(center, new Vector3(1, 0, 1));
                    Gizmos.DrawRay(center, Vector3.up * 0.25f);
                    break;
            }
        }
    }
}
