// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>One operation with its settings, as stored in a GeometryRecipe.</summary>
    [Serializable]
    public abstract class GeometryStep
    {
        [Tooltip("Skip this step.")]
        public bool disabled;

        /// <summary>The name shown in tools.</summary>
        public abstract string Title { get; }

        /// <summary>Runs anything the operation needs first (on this thread).</summary>
        public virtual void Prepare(AgesMesh mesh) { }

        /// <summary>The operation on `mesh`, in place.</summary>
        public abstract GeometryRequest Create(AgesMesh mesh);

        /// <summary>Prepares and runs the step on this thread.</summary>
        public GeometryReport Apply(AgesMesh mesh, bool parallel = true)
        {
            Prepare(mesh);
            using (var request = Create(mesh)) return request.Execute(parallel);
        }
    }

    [Serializable]
    public sealed class SimplifyStep : GeometryStep
    {
        [Tooltip("When to stop collapsing edges.")]
        public SimplifyGoal goal = SimplifyGoal.Triangles;
        [Tooltip("Triangles (or vertices) to keep, as a percentage of the input.")]
        [Range(0.1f, 100)] public float percent = 50;
        [Tooltip("Exact count to keep instead of the percentage. 0 = use the percentage.")]
        [Min(0)] public int count;
        [Tooltip("Largest allowed deviation (Max Error goal) or shortest edge (Edge Length goal).")]
        [AgesUnit("m"), Min(0)] public float distance = 0.01f;
        [Tooltip("How collapse cost is measured.")]
        public QuadricKind quadric = QuadricKind.Attribute;
        [Tooltip("Do not move open edges.")]
        public bool preserveBoundary = true;
        [Tooltip("Allow collapses along UV and normal seams.")]
        public bool collapseSeams = true;

        public override string Title => "Simplify";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var info = mesh.Info;
            int current = goal == SimplifyGoal.Vertices ? info.vertex_count : info.triangle_count;
            var o = GeometryDefaults.Simplify(count > 0 ? count : Mathf.Max(1, Mathf.RoundToInt(current * percent / 100f)));
            o.target = (int)goal;
            o.quadric = (int)quadric;
            o.max_error = distance;
            o.min_edge_length = distance;
            if (!preserveBoundary) o.flags |= AgesGeomH.AGES_GEOM_SIMPLIFY_NO_PRESERVE_BOUNDARY;
            if (!collapseSeams) o.flags |= AgesGeomH.AGES_GEOM_SIMPLIFY_NO_SEAM_COLLAPSE;
            return AgesGeometry.Simplify(mesh, o);
        }
    }

    [Serializable]
    public sealed class RemeshStep : GeometryStep
    {
        [Tooltip("Edge length to aim for. 0 = the input's average.")]
        [AgesUnit("m"), Min(0)] public float edgeLength;
        [Range(1, 100)] public int passes = 20;
        [Tooltip("How strongly vertices are relaxed each pass.")]
        [Range(0, 1)] public float smoothing = 0.1f;
        [Tooltip("How vertices are relaxed: uniform, cotangent, or mean value weights.")]
        public RemeshSmoothing smoothType = RemeshSmoothing.Uniform;
        [Tooltip("Keep vertices on the input surface.")]
        public bool reproject = true;
        [Tooltip("Do not change open edges.")]
        public bool preserveBoundary;

        public override string Title => "Remesh";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.Remesh(edgeLength);
            o.passes = passes;
            o.smooth_speed = Mathf.Max(1e-6f, smoothing);
            o.smooth_type = (int)smoothType;
            if (smoothing <= 0) o.flags |= AgesGeomH.AGES_GEOM_REMESH_NO_SMOOTHING;
            if (!reproject) o.flags |= AgesGeomH.AGES_GEOM_REMESH_NO_REPROJECT;
            if (preserveBoundary) o.mesh_boundary = AgesGeomH.AGES_GEOM_EDGE_FIXED;
            return AgesGeometry.Remesh(mesh, o);
        }
    }

    [Serializable]
    public sealed class NormalsStep : GeometryStep
    {
        [Tooltip("How normals are rebuilt: keep, per vertex, per triangle, split by angle, or split by group.")]
        public NormalsMode mode = NormalsMode.SplitByAngle;
        [Tooltip("Edges sharper than this stay hard (Split By Angle).")]
        [AgesUnit("°"), Range(0, 180)] public float splitAngle = 60;
        [Tooltip("Flip the direction of the normals.")]
        public bool invert;

        public override string Title => "Normals";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.Normals(mode, splitAngle);
            if (invert) o.flags |= AgesGeomH.AGES_GEOM_NORMALS_INVERT;
            return AgesGeometry.Normals(mesh, o);
        }
    }

    [Serializable]
    public sealed class TangentsStep : GeometryStep
    {
        [Tooltip("How tangents are calculated: MikkTSpace, averaged, or per triangle.")]
        public TangentMethod method = TangentMethod.MikkTSpace;
        [Tooltip("UV channel the tangents follow.")]
        [Range(0, 7)] public int uvChannel;

        public override string Title => "Tangents";

        public override void Prepare(AgesMesh mesh)
        {
            if ((mesh.Info.attributes & AgesGeomH.AGES_GEOM_ATTR_NORMALS) == 0) new NormalsStep().Apply(mesh);
        }

        public override GeometryRequest Create(AgesMesh mesh) =>
            AgesGeometry.Tangents(mesh, GeometryDefaults.Tangents(uvChannel, method));
    }

    [Serializable]
    public sealed class UnwrapStep : GeometryStep
    {
        [Tooltip("How the mesh is unwrapped to UVs: atlas, patches, conformal, spectral, or box.")]
        public UnwrapMethod method = UnwrapMethod.Atlas;
        [Tooltip("Channel to write. Unity bakes lightmaps from channel 1.")]
        [Range(0, 7)] public int uvChannel = 1;
        [Tooltip("Size the islands are packed for.")]
        [AgesUnit("px"), Range(64, 8192)] public int resolution = 1024;
        [Tooltip("Space between islands.")]
        [AgesUnit("px"), Range(0, 32)] public float padding = 2;
        [Tooltip("Patch count (Patches method).")]
        [Min(1)] public int patches = 100;
        [Tooltip("Projection box size (Box method). 0 = the mesh bounds.")]
        [AgesUnit("m"), Min(0)] public float boxSize;

        public override string Title => "Unwrap";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.Unwrap(method, uvChannel);
            o.resolution = resolution;
            o.gutter = Mathf.Max(padding, 1e-3f);
            o.target_patches = patches;
            o.box_size = boxSize;
            return AgesGeometry.Unwrap(mesh, o);
        }
    }

    [Serializable]
    public sealed class PackStep : GeometryStep
    {
        [Range(0, 7)] public int uvChannel;
        [AgesUnit("px"), Range(64, 8192)] public int resolution = 1024;
        [AgesUnit("px"), Range(0, 32)] public float padding = 2;
        [Tooltip("Size islands by their size on the surface.")]
        public bool evenTexelDensity = true;

        public override string Title => "Pack";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.Pack(uvChannel, resolution, Mathf.Max(padding, 1e-3f));
            if (evenTexelDensity) o.flags |= AgesGeomH.AGES_GEOM_PACK_TEXEL_RATIO;
            return AgesGeometry.PackUvs(mesh, o);
        }
    }

    [Serializable]
    public sealed class FillHolesStep : GeometryStep
    {
        [Tooltip("How holes are filled: minimal area, fan, ear clip, planar, or smooth.")]
        public FillMethod method = FillMethod.MinimalArea;
        [Tooltip("Leave holes with more edges than this open. 0 = fill all.")]
        [Min(0)] public int maxHoleEdges;

        public override string Title => "Fill Holes";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.FillHoles(method);
            o.max_hole_edges = maxHoleEdges;
            return AgesGeometry.FillHoles(mesh, o);
        }
    }

    [Serializable]
    public sealed class WeldStep : GeometryStep
    {
        [Tooltip("Open edges closer than this are merged.")]
        [AgesUnit("m"), Min(0)] public float tolerance = 1e-5f;

        public override string Title => "Weld";

        public override GeometryRequest Create(AgesMesh mesh) =>
            AgesGeometry.Weld(mesh, GeometryDefaults.Weld(Mathf.Max(1e-9f, tolerance)));
    }

    [Serializable]
    public sealed class OrientStep : GeometryStep
    {
        [Tooltip("Turn every triangle around afterwards.")]
        public bool invert;

        public override string Title => "Orient";

        public override GeometryRequest Create(AgesMesh mesh) => AgesGeometry.Orient(mesh, GeometryDefaults.Orient(invert));
    }

    [Serializable]
    public sealed class SelfUnionStep : GeometryStep
    {
        [Tooltip("Remove open flaps the union leaves behind.")]
        public bool trimFlaps;

        public override string Title => "Self Union";

        public override GeometryRequest Create(AgesMesh mesh) => AgesGeometry.SelfUnion(mesh, GeometryDefaults.SelfUnion(trimFlaps));
    }

    [Serializable]
    public sealed class VoxelWrapStep : GeometryStep
    {
        [Tooltip("Voxel size. 0 = the largest side / 64.")]
        [AgesUnit("m"), Min(0)] public float cellSize;
        [Tooltip("How inside a point must be to count as solid.")]
        [Range(0.05f, 0.95f)] public float insideThreshold = 0.5f;

        public override string Title => "Voxel Wrap";

        public override GeometryRequest Create(AgesMesh mesh)
        {
            var o = GeometryDefaults.Solidify(cellSize);
            o.winding_threshold = insideThreshold;
            return AgesGeometry.Solidify(mesh, o);
        }
    }

    [Serializable]
    public sealed class OffsetStep : GeometryStep
    {
        [Tooltip("How the surface is offset: dilate, contract, close, or open.")]
        public OffsetKind kind = OffsetKind.Dilate;
        [AgesUnit("m"), Min(1e-5f)] public float distance = 0.05f;
        [Tooltip("Voxel size. 0 = distance / 4.")]
        [AgesUnit("m"), Min(0)] public float cellSize;

        public override string Title => "Offset";

        public override GeometryRequest Create(AgesMesh mesh) =>
            AgesGeometry.Offset(mesh, GeometryDefaults.Offset(kind, distance, cellSize));
    }

    [Serializable]
    public sealed class ConvexHullStep : GeometryStep
    {
        [Tooltip("Most vertices of the hull. 0 = the exact hull.")]
        [Min(0)] public int maxVertices = 64;

        public override string Title => "Convex Hull";

        public override GeometryRequest Create(AgesMesh mesh) =>
            AgesGeometry.ConvexHull(mesh, mesh, GeometryDefaults.ConvexHull(maxVertices));
    }
}
