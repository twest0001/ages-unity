// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Geometry.EditorTools
{
    /// <summary>The tools window's parameters, as serialized fields so edits are undoable.</summary>
    internal sealed class GeometryToolState : ScriptableObject
    {
        // boolean
        public BooleanKind booleanKind = BooleanKind.Difference;
        [Tooltip("Collapse the small triangles the cut makes.")]
        public bool booleanSimplifyCut = true;
        // plane cut (in the target's space)
        public Vector3 planePoint;
        public Vector3 planeNormal = Vector3.up;
        public CapMethod cap = CapMethod.Delaunay;
        [Tooltip("Also keep the part behind the plane, as a second object.")]
        public bool keepBothSides;

        public SelfUnionStep selfUnion = new SelfUnionStep();
        public FillHolesStep fillHoles = new FillHolesStep();
        public WeldStep weld = new WeldStep();
        public OrientStep orient = new OrientStep();
        public ConvexHullStep convexHull = new ConvexHullStep();
        public SimplifyStep simplify = new SimplifyStep();
        public RemeshStep remesh = new RemeshStep();
        public NormalsStep normals = new NormalsStep();
        public TangentsStep tangents = new TangentsStep();
        public UnwrapStep unwrap = new UnwrapStep { uvChannel = 0 };
        public PackStep pack = new PackStep();
        public UnwrapStep lightmap = new UnwrapStep { uvChannel = 1, resolution = 1024, padding = 3 };
        public VoxelWrapStep voxelWrap = new VoxelWrapStep();
        public OffsetStep offset = new OffsetStep();
    }
}
