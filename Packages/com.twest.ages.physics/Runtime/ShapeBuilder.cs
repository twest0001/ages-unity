// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>Anything that contributes shapes to a body: an AGES collider, or a mirrored Unity one.</summary>
    internal interface IShapeSource
    {
        /// <summary>The component hits and events report.</summary>
        Component Owner { get; }
        void AppendShapes(ShapeBuilder builder);
    }

    /// <summary>The per-shape settings that are not geometry.</summary>
    internal struct ShapeStyle
    {
        public uint Flags;              // AGES_PHYS_SHAPE_*
        public AgesPhysFilter Filter;
        public ulong Material;
        public ulong[] FaceMaterials;   // MESH / HEIGHTFIELD only
        public float WalkableSlopeCos;
    }

    /// <summary>Collects one body's shape descriptions in the body's frame.</summary>
    internal sealed unsafe class ShapeBuilder
    {
        public Vector3 BodyPosition;
        public Quaternion BodyRotation = Quaternion.identity;
        public bool Dynamic;
        public AgesCollisionSettings Settings;

        public readonly List<AgesPhysShapeDesc> Shapes = new List<AgesPhysShapeDesc>();
        /// <summary>Shape index to the source that added it.</summary>
        public readonly List<IShapeSource> Owners = new List<IShapeSource>();
        readonly List<int> _faceStart = new List<int>();
        readonly List<ulong> _faceIds = new List<ulong>();
        IShapeSource _current;

        public void Begin(Vector3 position, Quaternion rotation, bool dynamic, AgesCollisionSettings settings)
        {
            BodyPosition = position;
            BodyRotation = rotation;
            Dynamic = dynamic;
            Settings = settings;
            Shapes.Clear();
            Owners.Clear();
            _faceStart.Clear();
            _faceIds.Clear();
        }

        public void Append(IShapeSource source)
        {
            _current = source;
            source.AppendShapes(this);
        }

        public AgesPhysFilter Filter(string preset, int layer)
        {
            var p = Settings != null ? Settings.Resolve(preset, layer, Dynamic) : AgesCollisionSettings.BuiltIn(Dynamic);
            return p.ToNative();
        }

        void Add(int geom, Vector3 worldPosition, Quaternion worldRotation, Vector3 scale, in ShapeStyle style, AgesPhysShapeDesc desc)
        {
            if (Shapes.Count >= AgesPhysH.AGES_PHYS_MAX_SHAPES_PER_BODY) return;
            var inverse = Quaternion.Inverse(BodyRotation);
            desc.local = new AgesTransform
            {
                pos = (inverse * (worldPosition - BodyPosition)).ToAges(),
                rot = (inverse * worldRotation).normalized.ToAges(),
                scale = scale.ToAges(),
            };
            desc.geom = geom;
            desc.flags = style.Flags;
            desc.filter = style.Filter;
            desc.material_id = style.Material;
            desc.walkable_slope_cos = style.WalkableSlopeCos;
            _faceStart.Add(_faceIds.Count);
            if (style.FaceMaterials != null)
            {
                desc.face_material_count = (uint)style.FaceMaterials.Length;
                _faceIds.AddRange(style.FaceMaterials);
            }
            Shapes.Add(desc);
            Owners.Add(_current);
        }

        public void Sphere(Vector3 worldCenter, float radius, in ShapeStyle style)
        {
            if (radius <= 0) return;
            Add(AgesPhysH.AGES_PHYS_GEOM_SPHERE, worldCenter, BodyRotation, Vector3.one, style,
                new AgesPhysShapeDesc { radius = radius });
        }

        public void Box(Vector3 worldCenter, Quaternion worldRotation, Vector3 halfExtents, in ShapeStyle style)
        {
            halfExtents = Vector3.Max(halfExtents, Vector3.one * 1e-4f);
            Add(AgesPhysH.AGES_PHYS_GEOM_BOX, worldCenter, worldRotation, Vector3.one, style,
                new AgesPhysShapeDesc { p0 = halfExtents.ToAges() });
        }

        /// <summary>A capsule along `axis` (in worldRotation's frame); halfSegment excludes the caps.</summary>
        public void Capsule(Vector3 worldCenter, Quaternion worldRotation, Vector3 axis, float halfSegment, float radius, in ShapeStyle style)
        {
            if (radius <= 0) return;
            if (halfSegment <= 1e-5f)
            {
                Sphere(worldCenter, radius, style);
                return;
            }
            Add(AgesPhysH.AGES_PHYS_GEOM_CAPSULE, worldCenter, worldRotation, Vector3.one, style,
                new AgesPhysShapeDesc { p0 = (-axis * halfSegment).ToAges(), p1 = (axis * halfSegment).ToAges(), radius = radius });
        }

        /// <summary>A registered convex hull, mesh or height field.</summary>
        public void Geometry(int geom, ulong geometryId, Vector3 worldPosition, Quaternion worldRotation, Vector3 scale, in ShapeStyle style)
        {
            Add(geom, worldPosition, worldRotation, scale, style, new AgesPhysShapeDesc { geometry_id = geometryId, margin = -1f });
        }

        /// <summary>A terrain cooked by PhysCooker.CookTerrain, its minimum x/z corner at `origin`.</summary>
        public void HeightField(ulong geometryId, Vector3 origin, in ShapeStyle style)
        {
            var info = PhysSystem.GeometryInfo(geometryId);
            float width = info.bounds_min.x + info.bounds_max.x;
            Geometry(AgesPhysH.AGES_PHYS_GEOM_HEIGHTFIELD, geometryId, origin + Vector3.right * width, Quaternion.identity,
                     new Vector3(-1, 1, 1), style);
        }

        /// <summary>Calls `use` with the shape array, face material pointers fixed up and pinned.</summary>
        public int WithShapes(ShapeCall use)
        {
            var shapes = Shapes.ToArray();
            var faces = _faceIds.ToArray();
            fixed (ulong* f = faces)
            fixed (AgesPhysShapeDesc* s = shapes)
            {
                for (int i = 0; i < shapes.Length; i++)
                    if (s[i].face_material_count > 0) s[i].face_materials = f + _faceStart[i];
                return use(s, (uint)shapes.Length);
            }
        }

        public delegate int ShapeCall(AgesPhysShapeDesc* shapes, uint count);
    }

    internal static class AgesConvert
    {
        public static AgesVec3 ToAges(this Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(this AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToAges(this Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion ToUnity(this AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);
        public static AgesTransform ToAges(Vector3 position, Quaternion rotation) =>
            new AgesTransform { pos = position.ToAges(), rot = rotation.normalized.ToAges(), scale = Vector3.one.ToAges() };
        public static Vector3 Abs(this Vector3 v) => new Vector3(Mathf.Abs(v.x), Mathf.Abs(v.y), Mathf.Abs(v.z));
    }
}
