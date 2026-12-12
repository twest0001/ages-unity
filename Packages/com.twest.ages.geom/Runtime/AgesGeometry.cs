// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// Every mesh operation, as a request: call Execute() to run it now or Run() to run it
    /// as a job. Operations are transactional: when one fails or is cancelled, its meshes
    /// are unchanged.
    ///
    ///   AgesGeometry.Boolean(a, b, a, GeometryDefaults.Boolean(BooleanKind.Difference)).Execute();
    ///   var op = AgesGeometry.Simplify(mesh, GeometryDefaults.Simplify(1000)).Run();
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesGeometry
    {
        static AgesMesh[] M(params AgesMesh[] meshes) => meshes;
        static readonly AgesMesh[] None = new AgesMesh[0];

        static void Merge(AgesMesh into, AgesMesh a, AgesMesh b)
        {
            into.uvMask = a.uvMask | (b?.uvMask ?? 0);
            into.submeshCount = Math.Max(a.submeshCount, b?.submeshCount ?? 0);
        }

        /// <summary>Boolean of two meshes into `output` (which may be a or b). The placements put a and b in a common space.</summary>
        public static GeometryRequest Boolean(AgesMesh a, AgesMesh b, AgesMesh output, AgesGeomBooleanOpts options,
                                              Matrix4x4? placeA = null, Matrix4x4? placeB = null)
        {
            options.a = a.handle;
            options.b = b.handle;
            options.@out = output.handle;
            var r = GeometryRequest.Create(OpKind.Boolean, "Boolean", a == output || b == output ? M(a == output ? b : a) : M(a, b),
                                           M(output), options, () => Merge(output, a, b));
            ref var o = ref r.Options<AgesGeomBooleanOpts>();
            if (placeA.HasValue) SetPlacement(ref o.transform_a, r.transforms, placeA.Value);
            if (placeB.HasValue) SetPlacement(ref o.transform_b, r.transforms + 1, placeB.Value);
            return r;
        }

        static void SetPlacement(ref AgesTransform* field, AgesTransform* storage, Matrix4x4 m)
        {
            *storage = GeomMath.Transform(m);
            field = storage;
        }

        /// <summary>Changes where a boolean request places its inputs (only for ones given a placement).</summary>
        public static void SetBooleanPlacement(GeometryRequest request, Matrix4x4? placeA, Matrix4x4? placeB)
        {
            ref var o = ref request.Options<AgesGeomBooleanOpts>();
            if (placeA.HasValue) SetPlacement(ref o.transform_a, request.transforms, placeA.Value);
            if (placeB.HasValue) SetPlacement(ref o.transform_b, request.transforms + 1, placeB.Value);
        }

        /// <summary>Resolves a mesh's self-intersections, in place or into `output`.</summary>
        public static GeometryRequest SelfUnion(AgesMesh mesh, AgesGeomSelfUnionOpts options, AgesMesh output = null)
        {
            options.mesh = mesh.handle;
            options.@out = output?.handle ?? default;
            return InPlaceOr(OpKind.SelfUnion, "Self union", mesh, output, options);
        }

        /// <summary>
        /// Keeps the side the plane's normal points to (plane in the mesh's space) and caps
        /// the cut. `other`, if given, receives the opposite part.
        /// </summary>
        public static GeometryRequest PlaneCut(AgesMesh mesh, Plane plane, AgesMesh other, AgesGeomPlaneCutOpts options)
        {
            options.mesh = mesh.handle;
            options.other = other?.handle ?? default;
            options.plane_point = GeomMath.Vec(-plane.normal * plane.distance);
            options.plane_normal = GeomMath.Vec(plane.normal);
            int capId = options.cap_material_id;
            return GeometryRequest.Create(OpKind.PlaneCut, "Plane cut", None, other == null ? M(mesh) : M(mesh, other), options, () =>
            {
                if (capId >= 0) mesh.submeshCount = Math.Max(mesh.submeshCount, capId + 1);
                mesh.uvMask |= 1;
                if (other != null) Merge(other, mesh, null);
            });
        }

        public static GeometryRequest FillHoles(AgesMesh mesh, AgesGeomFillHolesOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.FillHoles, "Fill holes", None, M(mesh), options);
        }

        public static GeometryRequest Weld(AgesMesh mesh, AgesGeomWeldOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.Weld, "Weld", None, M(mesh), options);
        }

        public static GeometryRequest Orient(AgesMesh mesh, AgesGeomOrientOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.Orient, "Orient", None, M(mesh), options);
        }

        /// <summary>Labels connected parts 0..n-1 (Count0 = n).</summary>
        public static GeometryRequest Components(AgesMesh mesh, AgesGeomComponentsOpts options)
        {
            options.mesh = mesh.handle;
            bool material = options.key == (int)TriangleKey.Material;
            var r = GeometryRequest.Create(OpKind.Components, "Components", None, M(mesh), options);
            if (material) mesh.submeshCount = 0;
            return r;
        }

        public static GeometryRequest Extract(AgesMesh mesh, AgesMesh output, AgesGeomExtractOpts options)
        {
            options.mesh = mesh.handle;
            options.@out = output.handle;
            bool remove = (options.flags & AgesGeomH.AGES_GEOM_EXTRACT_REMOVE) != 0;
            return GeometryRequest.Create(OpKind.Extract, "Extract", remove ? None : M(mesh),
                                          remove ? M(mesh, output) : M(output), options, () => Merge(output, mesh, null));
        }

        /// <summary>Convex hull of a mesh's vertices into `output` (which has positions and normals only).</summary>
        public static GeometryRequest ConvexHull(AgesMesh mesh, AgesMesh output, AgesGeomHullOpts options)
        {
            options.mesh = mesh.handle;
            options.@out = output.handle;
            return GeometryRequest.Create(OpKind.ConvexHull, "Convex hull", mesh == output ? None : M(mesh), M(output), options,
                                          () => { output.uvMask = 0; output.submeshCount = 1; });
        }

        /// <summary>Convex hull of points; keep the array alive until the operation finishes.</summary>
        public static GeometryRequest ConvexHull(NativeArray<Vector3> points, AgesMesh output, AgesGeomHullOpts options)
        {
            options.mesh = default;
            options.points = AgesCore.ReadView(points);
            options.@out = output.handle;
            return GeometryRequest.Create(OpKind.ConvexHull, "Convex hull", None, M(output), options,
                                          () => { output.uvMask = 0; output.submeshCount = 1; });
        }

        /// <summary>Fewer triangles, in place or into `output`. Value0 = the largest collapse error.</summary>
        public static GeometryRequest Simplify(AgesMesh mesh, AgesGeomSimplifyOpts options, AgesMesh output = null)
        {
            options.mesh = mesh.handle;
            options.@out = output?.handle ?? default;
            return InPlaceOr(OpKind.Simplify, "Simplify", mesh, output, options);
        }

        /// <summary>Evenly sized triangles, in place or into `output`.</summary>
        public static GeometryRequest Remesh(AgesMesh mesh, AgesGeomRemeshOpts options, AgesMesh output = null)
        {
            options.mesh = mesh.handle;
            options.@out = output?.handle ?? default;
            return InPlaceOr(OpKind.Remesh, "Remesh", mesh, output, options);
        }

        public static GeometryRequest Normals(AgesMesh mesh, AgesGeomNormalsOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.Normals, "Normals", None, M(mesh), options);
        }

        public static GeometryRequest Tangents(AgesMesh mesh, AgesGeomTangentsOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.Tangents, "Tangents", None, M(mesh), options);
        }

        /// <summary>New UVs in one channel (Count0 = charts).</summary>
        public static GeometryRequest Unwrap(AgesMesh mesh, AgesGeomUnwrapOpts options)
        {
            options.mesh = mesh.handle;
            int layer = options.uv_layer;
            return GeometryRequest.Create(OpKind.Unwrap, "Unwrap", None, M(mesh), options, () => mesh.uvMask |= 1 << layer);
        }

        public static GeometryRequest PackUvs(AgesMesh mesh, AgesGeomPackOpts options)
        {
            options.mesh = mesh.handle;
            return GeometryRequest.Create(OpKind.Pack, "Pack", None, M(mesh), options);
        }

        /// <summary>The iso-surface of a grid (x fastest; below iso is inside). Keep the values alive until finished.</summary>
        public static GeometryRequest MarchingCubes(NativeArray<float> values, Vector3Int size, Vector3 origin, float cellSize,
                                                    AgesMesh output, AgesGeomMarchingCubesOpts options)
        {
            if (values.Length < (long)size.x * size.y * size.z) throw new ArgumentException("fewer values than grid samples");
            options.@out = output.handle;
            options.grid = new AgesGeomGrid
            {
                values = AgesCore.ReadView(values),
                origin = GeomMath.Vec(origin),
                cell_size = cellSize,
                nx = (uint)size.x,
                ny = (uint)size.y,
                nz = (uint)size.z,
            };
            return GeometryRequest.Create(OpKind.MarchingCubes, "Marching cubes", None, M(output), options,
                                          () => { output.uvMask = 0; output.submeshCount = 1; });
        }

        /// <summary>Voxel wrap: a closed surface around the mesh's inside.</summary>
        public static GeometryRequest Solidify(AgesMesh mesh, AgesGeomSolidifyOpts options, AgesMesh output = null)
        {
            options.mesh = mesh.handle;
            options.@out = output?.handle ?? default;
            return InPlaceOr(OpKind.Solidify, "Voxel wrap", mesh, output, options);
        }

        /// <summary>Grows, shrinks, closes or opens the surface through a distance field.</summary>
        public static GeometryRequest Offset(AgesMesh mesh, AgesGeomMorphologyOpts options, AgesMesh output = null)
        {
            options.mesh = mesh.handle;
            options.@out = output?.handle ?? default;
            return InPlaceOr(OpKind.Offset, "Offset", mesh, output, options);
        }

        /// <summary>Signed distance samples of the mesh (negative inside). Keep the values alive until finished.</summary>
        public static GeometryRequest DistanceField(AgesMesh mesh, NativeArray<float> values, Vector3Int size, Vector3 origin,
                                                    float cellSize, AgesGeomSdfOpts options)
        {
            if (values.Length < (long)size.x * size.y * size.z) throw new ArgumentException("fewer values than grid samples");
            options.mesh = mesh.handle;
            options.values = AgesCore.View(values);
            options.origin = GeomMath.Vec(origin);
            options.cell_size = cellSize;
            options.nx = (uint)size.x;
            options.ny = (uint)size.y;
            options.nz = (uint)size.z;
            return GeometryRequest.Create(OpKind.DistanceField, "Distance field", M(mesh), None, options);
        }

        static GeometryRequest InPlaceOr<T>(OpKind kind, string name, AgesMesh mesh, AgesMesh output, T options) where T : unmanaged
        {
            if (output == null || output == mesh) return GeometryRequest.Create(kind, name, None, M(mesh), options);
            return GeometryRequest.Create(kind, name, M(mesh), M(output), options, () => Merge(output, mesh, null));
        }
    }
}
