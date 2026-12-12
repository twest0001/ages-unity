// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Pcg.Samples
{
    /// <summary>
    /// The sample's forest graph, built from code with <see cref="GraphBlobBuilder"/>:
    /// terrain, surface sampler, noise, density filter, minus the river and the
    /// clearing, random yaw and scale, self pruning, weighted meshes; lamps every
    /// 30 m along the river, dropped onto the terrain by raycasts; a few logs.
    /// Branches whose nodes the loaded library lacks are left out.
    /// </summary>
    public static unsafe class ForestGraph
    {
        public const string GroundTag = "Ground";
        public const string RiverTag = "River";
        public const string ExcludeTag = "Exclude";
        public const string DensityParameter = "Density";
        public const uint CellMetres = 64;

        public static bool HasExclusions => PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_DIFFERENCE);

        public static bool HasLamps => PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_SPLINE_SAMPLER) &&
                                       PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_WORLD_RAYCAST) &&
                                       PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_PREFAB_SPAWNER);

        public static bool HasLogs => PcgSystem.SupportsNode(AgesPcgNodesH.AGES_PCG_NODE_PREFAB_SPAWNER);

        static int Sources(GraphBlobBuilder g, uint kinds, string tag, string title)
        {
            var s = NodeDefaults.GetSources();
            s.kind_mask = kinds;
            s.tag_count = 1;
            s.tags[0] = AgesCore.NameId(tag);
            return g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_GET_SOURCES, s, title: title);
        }

        /// <summary>The cooked blob. Asset ids in the entries name meshes and prefabs of the graph asset.</summary>
        public static byte[] Build(SpawnEntry[] vegetation, SpawnEntry[] lamps, SpawnEntry[] logs,
                                   float pointsPerSquareMetre = 0.1f)
        {
            var g = new GraphBlobBuilder("Forest") { DefaultGrid = CellMetres };
            g.AddGridRadius(CellMetres, 192, 230);
            g.AddParameter(DensityParameter, pointsPerSquareMetre);

            int ground = Sources(g, AgesPcgH.AGES_PCG_DATA_HEIGHTFIELD, GroundTag, "Terrain");

            var sampler = NodeDefaults.SurfaceSampler();
            sampler.points_per_square_meter = pointsPerSquareMetre;
            sampler.looseness = 1;
            int sample = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER, sampler);
            g.Connect(ground, "Out", sample, "Surface");
            // The "Density" graph parameter drives the sampler through an override pin.
            var read = new AgesPcgGetParamSettings { param_name = AgesCore.NameId(DensityParameter) };
            int density = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_GET_PARAM, read, title: "Density");
            g.AddOverridePin(sample, "Points Per Square Meter", (uint)UnsafeUtility.GetFieldOffset(
                typeof(AgesPcgSurfaceSamplerSettings).GetField(nameof(AgesPcgSurfaceSamplerSettings.points_per_square_meter))));
            g.Connect(density, "Out", sample, "Points Per Square Meter");

            var noise = NodeDefaults.SpatialNoise();
            noise.transform.scale = new AgesPcgDvec3 { x = 2.5, y = 2.5, z = 2.5 }; // clumps about 40 m wide
            noise.contrast = 1.6f;
            int clumps = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SPATIAL_NOISE, noise);
            g.Connect(sample, "Out", clumps, "In");

            var keep = NodeDefaults.DensityFilter();
            keep.lower_bound = 0.4f;
            int thin = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_DENSITY_FILTER, keep);
            g.Connect(clumps, "Out", thin, "In");

            int clearing = -1, river = -1;
            if (HasExclusions)
            {
                clearing = Sources(g, AgesPcgH.AGES_PCG_DATA_VOLUME, ExcludeTag, "Clearing");
                river = Sources(g, AgesPcgH.AGES_PCG_DATA_SPLINE, RiverTag, "River");
            }
            int Cut(int points)
            {
                if (!HasExclusions) return points;
                int difference = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_DIFFERENCE, NodeDefaults.Difference());
                g.Connect(points, "Out", difference, "Source");
                g.Connect(clearing, "Out", difference, "Differences");
                g.Connect(river, "Out", difference, "Differences");
                return difference;
            }

            var move = NodeDefaults.TransformPoints();
            move.rotation_max = new AgesPcgDvec3 { y = 360 }; // yaw
            move.scale_min = new AgesPcgDvec3 { x = 0.8, y = 0.8, z = 0.8 };
            move.scale_max = new AgesPcgDvec3 { x = 1.2, y = 1.2, z = 1.2 };
            int vary = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_TRANSFORM_POINTS, move);
            g.Connect(Cut(thin), "Out", vary, "In");

            int prune = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SELF_PRUNING, NodeDefaults.SelfPruning());
            g.Connect(vary, "Out", prune, "In");

            int trees = g.AddMeshSpawner(vegetation);
            g.Connect(prune, "Out", trees, "In");
            g.Connect(trees, "Out", g.Output, "In");

            if (HasLogs && logs != null && logs.Length > 0)
            {
                var few = NodeDefaults.SurfaceSampler();
                few.points_per_square_meter = 0.0008f;
                few.point_extents = new AgesPcgDvec3 { x = 2, y = 2, z = 2 };
                int scatter = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER, few,
                                        seed: GraphBlobBuilder.DefaultSeed(AgesPcgNodesH.AGES_PCG_NODE_SURFACE_SAMPLER) + 1);
                g.Connect(ground, "Out", scatter, "Surface");
                var turn = NodeDefaults.TransformPoints();
                turn.rotation_max = new AgesPcgDvec3 { y = 360 };
                int turned = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_TRANSFORM_POINTS, turn);
                g.Connect(Cut(scatter), "Out", turned, "In");
                int spawn = g.AddPrefabSpawner(logs);
                g.Connect(turned, "Out", spawn, "In");
            }

            if (HasLamps && lamps != null && lamps.Length > 0)
            {
                int banks = Sources(g, AgesPcgH.AGES_PCG_DATA_SPLINE, RiverTag, "River banks");
                var along = NodeDefaults.SplineSampler();
                along.mode = AgesPcgNodesH.AGES_PCG_SPLINE_MODE_DISTANCE;
                along.distance_increment = 30;
                int posts = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_SPLINE_SAMPLER, along);
                g.Connect(banks, "Out", posts, "Spline");
                // Lift, then drop each post onto whatever is below.
                var lift = NodeDefaults.TransformPoints();
                lift.offset_min = lift.offset_max = new AgesPcgDvec3 { y = 200 };
                lift.absolute_offset = 1;
                int up = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_TRANSFORM_POINTS, lift);
                g.Connect(posts, "Out", up, "In");
                var ray = NodeDefaults.WorldRaycast();
                ray.apply_hit_normal = 0; // posts stay upright
                int drop = g.AddNode(AgesPcgNodesH.AGES_PCG_NODE_WORLD_RAYCAST, ray);
                g.Connect(up, "Out", drop, "In");
                int spawn = g.AddPrefabSpawner(lamps);
                g.Connect(drop, "Out", spawn, "In");
            }
            return g.Build();
        }
    }
}
