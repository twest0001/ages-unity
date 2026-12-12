// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.Geometry
{
    /// <summary>
    /// Options structs with every default written out (ages_geom.h also accepts zeros for
    /// them). Mesh handles are filled in by AgesGeometry. Distances are metres, angles degrees.
    /// </summary>
    public static unsafe class GeometryDefaults
    {
        public static AgesGeomBooleanOpts Boolean(BooleanKind kind = BooleanKind.Difference) => new AgesGeomBooleanOpts
        {
            size = (uint)sizeof(AgesGeomBooleanOpts),
            version = AgesGeomH.AGES_GEOM_BOOLEAN_OPTS_VERSION,
            operation = (int)kind,
            snap_tolerance = 1e-6,
            degenerate_edge_factor = 1.5,
            winding_threshold = 0.5,
            simplify_angle_deg = 0.1,
            simplify_quality = 0.5,
            uv_distort_tolerance = 1e-6f,
            normal_distort_deg = 0.01f,
        };

        public static AgesGeomSelfUnionOpts SelfUnion(bool trimFlaps = false) => new AgesGeomSelfUnionOpts
        {
            size = (uint)sizeof(AgesGeomSelfUnionOpts),
            version = AgesGeomH.AGES_GEOM_SELF_UNION_OPTS_VERSION,
            flags = trimFlaps ? AgesGeomH.AGES_GEOM_UNION_TRIM_FLAPS : 0u,
            snap_tolerance = 1e-6,
            degenerate_edge_factor = 1.5,
            normal_offset = 1e-6,
            winding_threshold = 0.5,
            simplify_angle_deg = 0.1,
            simplify_quality = 0.25,
            uv_distort_tolerance = 1e-6f,
            normal_distort_deg = 0.01f,
        };

        public static AgesGeomPlaneCutOpts PlaneCut(CapMethod cap = CapMethod.Delaunay) => new AgesGeomPlaneCutOpts
        {
            size = (uint)sizeof(AgesGeomPlaneCutOpts),
            version = AgesGeomH.AGES_GEOM_PLANE_CUT_OPTS_VERSION,
            plane_normal = new AgesVec3 { y = 1 },
            cap = (int)cap,
            cap_material_id = -1,
            cap_group = -1,
            uv_scale = 1,
            plane_tolerance = 1e-5f,
            degenerate_edge_tol = 1e-12,
        };

        public static AgesGeomFillHolesOpts FillHoles(FillMethod method = FillMethod.MinimalArea) => new AgesGeomFillHolesOpts
        {
            size = (uint)sizeof(AgesGeomFillHolesOpts),
            version = AgesGeomH.AGES_GEOM_FILL_HOLES_OPTS_VERSION,
            method = (int)method,
            material_id = -1,
            group = -1,
            developability_tolerance = 1e-4,
        };

        public static AgesGeomWeldOpts Weld(double tolerance = 1e-6) => new AgesGeomWeldOpts
        {
            size = (uint)sizeof(AgesGeomWeldOpts),
            version = AgesGeomH.AGES_GEOM_WELD_OPTS_VERSION,
            tolerance = tolerance,
            search_tolerance = 2 * tolerance,
        };

        public static AgesGeomOrientOpts Orient(bool invert = false) => new AgesGeomOrientOpts
        {
            size = (uint)sizeof(AgesGeomOrientOpts),
            version = AgesGeomH.AGES_GEOM_ORIENT_OPTS_VERSION,
            flags = invert ? AgesGeomH.AGES_GEOM_ORIENT_INVERT : 0u,
        };

        public static AgesGeomComponentsOpts Components(TriangleKey key = TriangleKey.Group) => new AgesGeomComponentsOpts
        {
            size = (uint)sizeof(AgesGeomComponentsOpts),
            version = AgesGeomH.AGES_GEOM_COMPONENTS_OPTS_VERSION,
            key = (int)key,
        };

        public static AgesGeomExtractOpts Extract(TriangleKey key, int value, bool remove = false) => new AgesGeomExtractOpts
        {
            size = (uint)sizeof(AgesGeomExtractOpts),
            version = AgesGeomH.AGES_GEOM_EXTRACT_OPTS_VERSION,
            key = (int)key,
            value = value,
            flags = remove ? AgesGeomH.AGES_GEOM_EXTRACT_REMOVE : 0u,
        };

        /// <summary>maxVertices 0 = the exact hull.</summary>
        public static AgesGeomHullOpts ConvexHull(int maxVertices = 0) => new AgesGeomHullOpts
        {
            size = (uint)sizeof(AgesGeomHullOpts),
            version = AgesGeomH.AGES_GEOM_HULL_OPTS_VERSION,
            max_vertices = maxVertices,
        };

        public static AgesGeomSimplifyOpts Simplify(int targetTriangles) => new AgesGeomSimplifyOpts
        {
            size = (uint)sizeof(AgesGeomSimplifyOpts),
            version = AgesGeomH.AGES_GEOM_SIMPLIFY_OPTS_VERSION,
            target = (int)SimplifyGoal.Triangles,
            quadric = (int)QuadricKind.Attribute,
            target_count = targetTriangles,
            planar_angle_deg = 0.1,
        };

        public static AgesGeomRemeshOpts Remesh(double targetEdgeLength = 0) => new AgesGeomRemeshOpts
        {
            size = (uint)sizeof(AgesGeomRemeshOpts),
            version = AgesGeomH.AGES_GEOM_REMESH_OPTS_VERSION,
            target_edge_length = targetEdgeLength,
            smooth_speed = 0.1,
            passes = 20,
        };

        public static AgesGeomNormalsOpts Normals(NormalsMode mode = NormalsMode.SplitByAngle, float splitAngle = 60) =>
            new AgesGeomNormalsOpts
            {
                size = (uint)sizeof(AgesGeomNormalsOpts),
                version = AgesGeomH.AGES_GEOM_NORMALS_OPTS_VERSION,
                topology = (int)mode,
                split_angle_deg = splitAngle,
            };

        public static AgesGeomTangentsOpts Tangents(int uvLayer = 0, TangentMethod method = TangentMethod.MikkTSpace) =>
            new AgesGeomTangentsOpts
            {
                size = (uint)sizeof(AgesGeomTangentsOpts),
                version = AgesGeomH.AGES_GEOM_TANGENTS_OPTS_VERSION,
                method = (int)method,
                uv_layer = uvLayer,
            };

        public static AgesGeomUnwrapOpts Unwrap(UnwrapMethod method = UnwrapMethod.Atlas, int uvLayer = 0) => new AgesGeomUnwrapOpts
        {
            size = (uint)sizeof(AgesGeomUnwrapOpts),
            version = AgesGeomH.AGES_GEOM_UNWRAP_OPTS_VERSION,
            method = (int)method,
            uv_layer = uvLayer,
            resolution = 512,
            gutter = 1,
            normal_deviation_weight = 2,
            roundness_weight = 0.01f,
            straightness_weight = 6,
            normal_seam_weight = 4,
            texture_seam_weight = 0.5f,
            max_cost = 2,
            max_iterations = 1,
            target_patches = 100,
            min_patch_size = 2,
            merging_threshold = 1.5f,
            max_normal_deviation_deg = 45,
        };

        public static AgesGeomPackOpts Pack(int uvLayer = 0, int resolution = 512, float gutter = 1) => new AgesGeomPackOpts
        {
            size = (uint)sizeof(AgesGeomPackOpts),
            version = AgesGeomH.AGES_GEOM_PACK_OPTS_VERSION,
            uv_layer = uvLayer,
            resolution = resolution,
            gutter = gutter,
        };

        public static AgesGeomMarchingCubesOpts MarchingCubes(float iso = 0) => new AgesGeomMarchingCubesOpts
        {
            size = (uint)sizeof(AgesGeomMarchingCubesOpts),
            version = AgesGeomH.AGES_GEOM_MARCHING_CUBES_OPTS_VERSION,
            iso_value = iso,
        };

        public static AgesGeomSolidifyOpts Solidify(double cellSize = 0) => new AgesGeomSolidifyOpts
        {
            size = (uint)sizeof(AgesGeomSolidifyOpts),
            version = AgesGeomH.AGES_GEOM_SOLIDIFY_OPTS_VERSION,
            cell_size = cellSize,
            winding_threshold = 0.5,
            surface_search_steps = 4,
        };

        public static AgesGeomMorphologyOpts Offset(OffsetKind kind, double distance, double cellSize = 0) =>
            new AgesGeomMorphologyOpts
            {
                size = (uint)sizeof(AgesGeomMorphologyOpts),
                version = AgesGeomH.AGES_GEOM_MORPHOLOGY_OPTS_VERSION,
                operation = (int)kind,
                distance = distance,
                grid_cell_size = cellSize,
            };

        public static AgesGeomSdfOpts DistanceField(float narrowBand = 0, bool signByWinding = false) => new AgesGeomSdfOpts
        {
            size = (uint)sizeof(AgesGeomSdfOpts),
            version = AgesGeomH.AGES_GEOM_SDF_OPTS_VERSION,
            narrow_band = narrowBand,
            flags = signByWinding ? AgesGeomH.AGES_GEOM_SDF_SIGN_WINDING : 0u,
        };
    }
}
