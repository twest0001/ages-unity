// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Elements/*.h, Public/MeshSelectors/*.h (pin names and
//   setting defaults, taken through AGES's derived header native/systems/pcg/epic/include/ages/ages_pcg_nodes.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using System.Collections.Generic;

namespace Ages.Pcg
{
    /// <summary>One standard pin of a node kind.</summary>
    public readonly struct NodePin
    {
        public readonly string Label;
        public readonly bool Output;
        public readonly uint DataMask;
        public readonly uint Flags;

        public NodePin(string label, bool output, uint dataMask, uint flags = 0)
        {
            Label = label;
            Output = output;
            DataMask = dataMask;
            Flags = flags;
        }
    }

    /// <summary>A node kind's name (also the source of its default seed), pins and settings version.</summary>
    public sealed class NodeKindInfo
    {
        public readonly int Kind;
        public readonly string Name;
        public readonly IReadOnlyList<NodePin> Pins;

        internal NodeKindInfo(int kind, string name, params NodePin[] pins)
        {
            Kind = kind;
            Name = name;
            Pins = pins;
        }
    }

    /// <summary>Pin tables of every node kind in ages_pcg_nodes.h.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class NodeCatalog
    {
        const uint Any = AgesPcgH.AGES_PCG_DATA_ANY, Spatial = AgesPcgH.AGES_PCG_DATA_SPATIAL;
        const uint Point = AgesPcgH.AGES_PCG_DATA_POINT, Required = AgesPcgGraphH.AGES_PCG_PINF_REQUIRED;

        static NodePin In(string label, uint mask, uint flags = 0) => new NodePin(label, false, mask, flags);
        static NodePin Out(string label, uint mask) => new NodePin(label, true, mask);

        static readonly Dictionary<int, NodeKindInfo> s_Kinds = Build();

        public static IEnumerable<NodeKindInfo> All => s_Kinds.Values;

        public static NodeKindInfo Find(int kind) => s_Kinds.TryGetValue(kind, out var k) ? k : null;

        static Dictionary<int, NodeKindInfo> Build()
        {
            var map = new Dictionary<int, NodeKindInfo>();
            void Add(int kind, string name, params NodePin[] pins) => map.Add(kind, new NodeKindInfo(kind, name, pins));
            // Point operations all take anything spatial and produce points.
            void PointOp(int kind, string name) => Add(kind, name, In("In", Spatial), Out("Out", Point));
            void Pass(int kind, string name) => Add(kind, name, In("In", Any), Out("Out", Any));

            Add(AgesPcgNodesH.AGES_PCG_NODE_INPUT, "Input", Out("In", AgesPcgH.AGES_PCG_DATA_VOLUME));
            Add(AgesPcgNodesH.AGES_PCG_NODE_OUTPUT, "Output", In("In", Any));
            Add(AgesPcgNodesH.AGES_PCG_NODE_GET_SOURCES, "GetSources", Out("Out", Any));
            Add(AgesPcgNodesH.AGES_PCG_NODE_GET_PARAM, "GetParam", Out("Out", AgesPcgH.AGES_PCG_DATA_PARAM));
            Add(AgesPcgNodesH.AGES_PCG_NODE_CREATE_POINTS, "CreatePoints", Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_CREATE_POINTS_GRID, "CreatePointsGrid", Out("Out", Point));
            Pass(AgesPcgNodesH.AGES_PCG_NODE_CREATE_ATTRIBUTE, "CreateAttribute");
            Add(AgesPcgNodesH.AGES_PCG_NODE_MERGE, "Merge", In("In", Point), Out("Out", Point));
            Pass(AgesPcgNodesH.AGES_PCG_NODE_ADD_TAGS, "AddTags");
            Add(AgesPcgNodesH.AGES_PCG_NODE_FILTER_BY_TAG, "FilterByTag",
                In("In", Any), Out("Inside Filter", Any), Out("Outside Filter", Any));
            Pass(AgesPcgNodesH.AGES_PCG_NODE_REROUTE, "Reroute");
            Add(AgesPcgNodesH.AGES_PCG_NODE_SUBGRAPH, "Subgraph");
            Pass(AgesPcgNodesH.AGES_PCG_NODE_GRID_SIZE, "GridSize");

            Add(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER, "SurfaceSampler",
                In("Surface", AgesPcgH.AGES_PCG_DATA_SURFACE | AgesPcgH.AGES_PCG_DATA_COMPOSITE, Required),
                In("Bounding Shape", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_SPLINE_SAMPLER, "SplineSampler",
                In("Spline", AgesPcgH.AGES_PCG_DATA_CURVE, Required), In("Bounding Shape", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_VOLUME_SAMPLER, "VolumeSampler",
                In("Volume", Spatial, Required), In("Bounding Shape", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_MESH_SAMPLER, "MeshSampler",
                In("Mesh", AgesPcgH.AGES_PCG_DATA_MESH, Required), Out("Out", Point));

            Add(AgesPcgNodesH.AGES_PCG_NODE_PROJECTION, "Projection",
                In("In", Spatial), In("Projection Target", Spatial), Out("Out", Spatial));
            Add(AgesPcgNodesH.AGES_PCG_NODE_DIFFERENCE, "Difference",
                In("Source", Spatial, Required), In("Differences", Spatial), Out("Out", Spatial));
            Add(AgesPcgNodesH.AGES_PCG_NODE_INTERSECTION, "Intersection", In("In", Spatial), Out("Out", Spatial));
            Add(AgesPcgNodesH.AGES_PCG_NODE_UNION, "Union", In("In", Spatial), Out("Out", Spatial));
            Add(AgesPcgNodesH.AGES_PCG_NODE_WORLD_RAYCAST, "WorldRaycast", In("In", Point, Required), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_WORLD_RAY_HIT, "WorldRayHit", Out("Out", AgesPcgH.AGES_PCG_DATA_HOST_SURFACE));

            PointOp(AgesPcgNodesH.AGES_PCG_NODE_TRANSFORM_POINTS, "TransformPoints");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_DENSITY_FILTER, "DensityFilter");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_DENSITY_REMAP, "DensityRemap");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_SELF_PRUNING, "SelfPruning");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_BOUNDS_MODIFIER, "BoundsModifier");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_EXTENTS_MODIFIER, "ExtentsModifier");
            Add(AgesPcgNodesH.AGES_PCG_NODE_COPY_POINTS, "CopyPoints",
                In("Source", Spatial), In("Target", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_DISTANCE, "Distance",
                In("Source", Spatial), In("Target", Spatial), Out("Out", Point));
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_SELECT_POINTS, "SelectPoints");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_SPATIAL_NOISE, "SpatialNoise");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_NORMAL_TO_DENSITY, "NormalToDensity");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_GENERATE_SEED, "GenerateSeed");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_MUTATE_SEED, "MutateSeed");
            PointOp(AgesPcgNodesH.AGES_PCG_NODE_ATTRIBUTE_NOISE, "AttributeNoise");

            foreach (var (kind, name) in new[] {
                (AgesPcgNodesH.AGES_PCG_NODE_ATTRIBUTE_FILTER, "AttributeFilter"),
                (AgesPcgNodesH.AGES_PCG_NODE_ATTRIBUTE_FILTER_RANGE, "AttributeFilterRange") })
                Add(kind, name, In("In", Any), In("Filter", Any), Out("Inside Filter", Any), Out("Outside Filter", Any));
            Add(AgesPcgNodesH.AGES_PCG_NODE_METADATA_MATHS, "MetadataMaths",
                In("InA", Any), In("InB", Any), In("InC", Any), Out("Out", Any));

            Add(AgesPcgNodesH.AGES_PCG_NODE_BRANCH, "Branch", In("In", Any), Out("Output A", Any), Out("Output B", Any));
            // A switch's option pins depend on its settings: add them in option order, "Default" last.
            Add(AgesPcgNodesH.AGES_PCG_NODE_SWITCH, "Switch", In("In", Any));

            Add(AgesPcgNodesH.AGES_PCG_NODE_MESH_SPAWNER, "MeshSpawner", In("In", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_PREFAB_SPAWNER, "PrefabSpawner", In("In", Spatial), Out("Out", Point));
            Add(AgesPcgNodesH.AGES_PCG_NODE_DEBUG, "Debug", In("In", Spatial), Out("Out", Spatial));
            return map;
        }
    }

    /// <summary>
    /// New-node settings for Unity (metres, Y up): the original defaults, converted
    /// from centimetres and Z up.
    /// </summary>
    public static unsafe class NodeDefaults
    {
        const uint None = AgesPcgH.AGES_PCG_NONE;

        static AgesPcgDvec3 V(double x, double y, double z) => new AgesPcgDvec3 { x = x, y = y, z = z };

        public static AgesPcgGetSourcesSettings GetSources() => new AgesPcgGetSourcesSettings
        {
            kind_mask = AgesPcgH.AGES_PCG_DATA_SPATIAL,
            tag_mode = AgesPcgNodesH.AGES_PCG_TAGS_ALL,
            output_mode = AgesPcgNodesH.AGES_PCG_GETSRC_PER_SOURCE,
        };

        public static AgesPcgMergeSettings Merge() => new AgesPcgMergeSettings { merge_attributes = 1 };

        public static AgesPcgCreatePointsGridSettings CreatePointsGrid() => new AgesPcgCreatePointsGridSettings
        {
            grid_extents = V(5, 0.5, 5),
            cell_size = V(1, 1, 1),
            point_steepness = 0.5f,
            set_points_bounds = 1,
            point_position = AgesPcgNodesH.AGES_PCG_POINTPOS_CELL_CENTER,
        };

        public static AgesPcgSurfaceSamplerSettings SurfaceSampler() => new AgesPcgSurfaceSamplerSettings
        {
            point_extents = V(0.5, 0.5, 0.5),
            points_per_square_meter = 0.1f,
            looseness = 1,
            apply_density_to_points = 1,
            point_steepness = 1,
        };

        public static AgesPcgSplineSamplerSettings SplineSampler() => new AgesPcgSplineSamplerSettings
        {
            subdivisions_per_segment = 1,
            distance_increment = 1,
            num_samples = 8,
            num_planar_subdivisions = 8,
            num_height_subdivisions = 8,
            interior_sample_spacing = 1,
            interior_border_sample_spacing = 1,
            point_steepness = 1,
        };

        public static AgesPcgDifferenceSettings Difference() => new AgesPcgDifferenceSettings
        {
            density_function = AgesPcgNodesH.AGES_PCG_DIFFDENS_MINIMUM,
            diff_attributes = 1,
        };

        public static AgesPcgWorldRaycastSettings WorldRaycast() => new AgesPcgWorldRaycastSettings
        {
            ray_direction = V(0, -1, 0),
            ray_length = 1000,
            origin_sel = None,
            ray_direction_sel = None,
            end_point_sel = None,
            ray_length_sel = None,
            layer_mask = 0xFFFFFFFFu,
            apply_hit_normal = 1,
        };

        public static AgesPcgTransformPointsSettings TransformPoints() => new AgesPcgTransformPointsSettings
        {
            scale_min = V(1, 1, 1),
            scale_max = V(1, 1, 1),
            uniform_scale = 1,
        };

        public static AgesPcgDensityFilterSettings DensityFilter() => new AgesPcgDensityFilterSettings
        {
            lower_bound = 0.5f,
            upper_bound = 1,
        };

        public static AgesPcgSelfPruningSettings SelfPruning() => new AgesPcgSelfPruningSettings
        {
            pruning_type = AgesPcgNodesH.AGES_PCG_PRUNE_LARGE_TO_SMALL,
            comparison_sel = None,
            radius_similarity_factor = 0.25f,
            randomized_pruning = 1,
        };

        public static AgesPcgSpatialNoiseSettings SpatialNoise()
        {
            var s = new AgesPcgSpatialNoiseSettings
            {
                random_offset = V(100000, 100000, 100000),
                voronoi_cell_randomness = 1,
                iterations = 4,
                contrast = 1,
                value_target_sel = None,
                voronoi_cell_id_sel = None,
                tiled_voronoi_resolution = 8,
                tiled_voronoi_edge_blend_cell_count = 2,
                edge_blend_distance = 1,
                edge_blend_curve_offset = 1,
                edge_blend_curve_intensity = 1,
            };
            s.transform.rot.w = 1;
            s.transform.scale = V(1, 1, 1);
            return s;
        }

        public static AgesPcgSpawnerSettings Spawner() => new AgesPcgSpawnerSettings
        {
            selector = AgesPcgNodesH.AGES_PCG_MESHSEL_WEIGHTED,
            attribute_sel = None,
            apply_bounds_to_points = 1,
            merge_inputs = 1,
        };

        public static AgesPcgDebugSettings Debug() => new AgesPcgDebugSettings { color_sel = None, point_scale = 1 };
    }
}
