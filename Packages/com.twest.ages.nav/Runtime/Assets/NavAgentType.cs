// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>The size an agent type has and how its navmesh is voxelised. Metres and degrees.</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Agent Type", fileName = "NavAgentType")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavAsset.png")]
    public sealed class NavAgentType : ScriptableObject
    {
        [Tooltip("Agent radius in meters; the navmesh keeps this far from walls.")]
        [Range(0.01f, 5f)] public float radius = 0.35f;
        [Tooltip("Agent height in meters; lower spaces are not walkable.")]
        [Range(0.05f, 10f)] public float height = 1.8f;
        [Tooltip("Tallest step or ledge in meters the agent can climb.")]
        [Range(0f, 2f)] public float maxClimb = 0.4f;
        [Tooltip("Steepest slope in degrees the agent can walk on.")]
        [Range(0f, 90f)] public float maxSlope = 45f;

        [Header("Voxels")]
        [Tooltip("Horizontal voxel size in meters used when baking; smaller is more accurate but slower and larger.")]
        [Range(0.01f, 2f)] public float cellSize = 0.1f;
        [Tooltip("Vertical voxel size in meters used when baking; smaller is more accurate but slower and larger.")]
        [Range(0.01f, 2f)] public float cellHeight = 0.05f;
        [Tooltip("Voxels along one side of a navmesh tile.")]
        [Range(16, 512)] public int tileCells = 64;

        [Header("Mesh")]
        [Tooltip("Longest polygon edge in meters along the boundary; 0 does not limit it.")]
        [Min(0f)] public float maxEdgeLength = 12f;
        [Tooltip("Largest distance in voxels that a simplified boundary may stray from the original; lower follows it more closely.")]
        [Range(0.1f, 10f)] public float maxEdgeError = 1.3f;
        [Tooltip("Smallest region area in square meters that is kept; smaller isolated islands are removed.")]
        [Min(0f)] public float minRegionArea = 0.64f;
        [Tooltip("Regions smaller than this area in square meters are merged into neighbors.")]
        [Min(0f)] public float mergeRegionArea = 4f;
        [Tooltip("Most vertices a navmesh polygon may have, 3 to 6.")]
        [Range(3, 6)] public int vertsPerPolygon = 6;
        [Tooltip("Spacing in meters of the height samples that shape the detail mesh; 0 disables detail sampling.")]
        [Min(0f)] public float detailSampleDistance = 0.6f;
        [Tooltip("Largest height error in meters allowed in the detail mesh; lower follows the surface more closely.")]
        [Min(0f)] public float detailSampleError = 0.05f;

        public float TileSize => cellSize * tileCells;

        public unsafe AgesNavSettings ToSettings() => new AgesNavSettings
        {
            size = (uint)sizeof(AgesNavSettings),
            version = AgesNavH.AGES_NAV_STRUCT_VERSION,
            agent_radius_m = radius,
            agent_height_m = height,
            agent_max_climb_m = maxClimb,
            agent_max_slope = maxSlope * Mathf.Deg2Rad,
            cell_size_m = cellSize,
            cell_height_m = cellHeight,
            tile_cells = tileCells,
            max_edge_len_m = maxEdgeLength,
            max_edge_error = maxEdgeError,
            min_region_area_m2 = minRegionArea,
            merge_region_area_m2 = mergeRegionArea,
            verts_per_poly = vertsPerPolygon,
            detail_sample_dist_m = detailSampleDistance,
            detail_sample_error_m = detailSampleError,
        };
    }
}
