// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Cloth
{
    public enum ClothShapeType { Sphere, Capsule, TaperedCapsule, Box, Convex }

    /// <summary>
    /// A collision shape on a bone (or any transform) that cloth collides with. Sizes are in
    /// the transform's local units.
    /// </summary>
    [AddComponentMenu("AGES/Cloth/Cloth Shape")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothShape.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothShape : MonoBehaviour
    {
        [Tooltip("Kind of collision shape: sphere, capsule, box or convex mesh.")]
        public ClothShapeType type = ClothShapeType.Capsule;
        [Tooltip("Shape center in meters, in the transform's local space.")]
        [AgesUnit("m")] public Vector3 center;
        [Tooltip("Rotation of the shape in the transform's frame, degrees.")]
        public Vector3 rotation;
        [Min(0.001f), AgesUnit("m"), Tooltip("Sphere radius, or the radius at the start of a capsule.")]
        public float radius = 0.08f;
        [Min(0.001f), AgesUnit("m"), Tooltip("Tapered capsule: radius at the end.")]
        public float endRadius = 0.05f;
        [Min(0), AgesUnit("m"), Tooltip("Capsules: distance between the two end centers, along the shape's Y axis.")]
        public float length = 0.3f;
        [AgesUnit("m"), Tooltip("Box half size.")]
        public Vector3 halfExtents = new Vector3(0.1f, 0.1f, 0.1f);
        [Tooltip("Convex shape: a mesh whose hull becomes the collider.")]
        public Mesh convexMesh;
        [Tooltip("Tapered capsule: collide only on the side facing the shape's +Z axis.")]
        public bool oneSided;

        /// <summary>Bumped on every edit so running instances pick the change up.</summary>
        public int Version { get; private set; }

        public void MarkChanged() => Version++;
        void OnValidate() => Version++;

        public Quaternion LocalRotation => Quaternion.Euler(rotation);

        /// <summary>Capsule end centres in the transform's frame.</summary>
        public void Segment(out Vector3 start, out Vector3 end)
        {
            var half = LocalRotation * Vector3.up * (length * 0.5f);
            start = center - half;
            end = center + half;
        }

        public bool Matches(CapsuleCollider c) => c && type == ClothShapeType.Capsule && c.transform == transform;

        /// <summary>Copies a PhysX collider on the same transform into this shape.</summary>
        public bool CopyFrom(Collider collider)
        {
            switch (collider)
            {
                case SphereCollider s:
                    type = ClothShapeType.Sphere;
                    center = s.center;
                    radius = s.radius;
                    break;
                case CapsuleCollider c:
                    type = ClothShapeType.Capsule;
                    center = c.center;
                    radius = c.radius;
                    length = Mathf.Max(0, c.height - 2 * c.radius);
                    rotation = c.direction == 0 ? new Vector3(0, 0, -90) : c.direction == 2 ? new Vector3(90, 0, 0) : Vector3.zero;
                    break;
                case BoxCollider b:
                    type = ClothShapeType.Box;
                    center = b.center;
                    halfExtents = b.size * 0.5f;
                    rotation = Vector3.zero;
                    break;
                case MeshCollider m when m.sharedMesh:
                    type = ClothShapeType.Convex;
                    convexMesh = m.sharedMesh;
                    center = Vector3.zero;
                    rotation = Vector3.zero;
                    break;
                default:
                    return false;
            }
            Version++;
            return true;
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(0.35f, 0.8f, 1f, 0.9f);
            Gizmos.matrix = transform.localToWorldMatrix;
            switch (type)
            {
                case ClothShapeType.Sphere:
                    Gizmos.DrawWireSphere(center, radius);
                    break;
                case ClothShapeType.Capsule:
                case ClothShapeType.TaperedCapsule:
                {
                    Segment(out var a, out var b);
                    float r1 = type == ClothShapeType.Capsule ? radius : endRadius;
                    Gizmos.DrawWireSphere(a, radius);
                    Gizmos.DrawWireSphere(b, r1);
                    var q = LocalRotation;
                    foreach (var side in new[] { Vector3.right, Vector3.left, Vector3.forward, Vector3.back })
                        Gizmos.DrawLine(a + q * side * radius, b + q * side * r1);
                    break;
                }
                case ClothShapeType.Box:
                    Gizmos.matrix *= Matrix4x4.TRS(center, LocalRotation, Vector3.one);
                    Gizmos.DrawWireCube(Vector3.zero, halfExtents * 2);
                    break;
                case ClothShapeType.Convex:
                    if (convexMesh) Gizmos.DrawWireMesh(convexMesh, center, LocalRotation);
                    break;
            }
        }
    }
}
