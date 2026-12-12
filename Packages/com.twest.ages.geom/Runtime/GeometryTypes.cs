// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Geometry
{
    public enum PrimitiveKind
    {
        Box = 1,
        Sphere = 2,
        Capsule = 3,
        Cylinder = 4,
        Plane = 5,
        Disc = 6,
        BoxSphere = 7,
    }

    [Flags]
    public enum PrimitiveFlags : uint
    {
        None = 0,
        NoUvs = 1,
        NoNormals = 2,
        FaceGroups = 4,
    }

    public enum TriangleKey { Material = 0, Group = 1 }

    public enum BooleanKind
    {
        Union = 0,
        Difference = 1,
        Intersect = 2,
        TrimInside = 3,
        TrimOutside = 4,
        GroupInside = 5,
        GroupOutside = 6,
    }

    public enum CapMethod { Delaunay = 0, None = 1, Fan = 2, MinimalArea = 3 }
    public enum FillMethod { MinimalArea = 0, Fan = 1, EarClip = 2, Planar = 3, Smooth = 4 }
    public enum SimplifyGoal { Triangles = 0, Vertices = 1, MaxError = 2, EdgeLength = 3, Planar = 4 }
    public enum QuadricKind { Attribute = 0, AttributeV2 = 1, Plain = 2, Volume = 3 }
    public enum RemeshSmoothing { Uniform = 0, Cotangent = 1, MeanValue = 2 }
    public enum NormalsMode { Keep = 0, PerVertex = 1, PerTriangle = 2, SplitByAngle = 3, SplitByGroup = 4 }
    public enum TangentMethod { MikkTSpace = 0, Averaged = 1, PerTriangle = 2 }
    public enum UnwrapMethod { Atlas = 0, Patches = 1, Conformal = 2, Spectral = 3, Box = 4 }
    public enum OffsetKind { Dilate = 0, Contract = 1, Close = 2, Open = 3 }

    /// <summary>Unity types to the C ABI's.</summary>
    public static class GeomMath
    {
        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static AgesVec3 Vec(float3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 Vector(AgesVec3 v) => new Vector3(v.x, v.y, v.z);

        /// <summary>
        /// Position, rotation and scale of a matrix. Shear (a non-uniformly scaled parent
        /// with a rotated child) cannot be carried over.
        /// </summary>
        public static AgesTransform Transform(Matrix4x4 m)
        {
            Vector3 p = m.GetPosition();
            Quaternion q = m.rotation;
            Vector3 s = m.lossyScale;
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                pos = Vec(p),
                scale = Vec(s),
            };
        }

        /// <summary>A plane in the local space of `t` from a plane in world space.</summary>
        public static Plane ToLocal(UnityEngine.Transform t, Plane world)
        {
            Vector3 point = t.InverseTransformPoint(world.ClosestPointOnPlane(t.position));
            // Normals transform by the inverse transpose, which for world to local is localToWorld's transpose.
            Vector3 normal = t.localToWorldMatrix.transpose.MultiplyVector(world.normal).normalized;
            return new Plane(normal, point);
        }
    }
}
