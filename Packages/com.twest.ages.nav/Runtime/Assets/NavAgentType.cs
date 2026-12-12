// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>The size an agent type has and how its navmesh is voxelised. Metres and degrees.</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Agent Type", fileName = "NavAgentType")]
    public sealed class NavAgentType : ScriptableObject
    {
        [Range(0.01f, 5f)] public float radius = 0.35f;
        [Range(0.05f, 10f)] public float height = 1.8f;
        [Range(0f, 2f)] public float maxClimb = 0.4f;
        [Range(0f, 90f)] public float maxSlope = 45f;

        [Header("Voxels")]
        [Range(0.01f, 2f)] public float cellSize = 0.1f;
        [Range(0.01f, 2f)] public float cellHeight = 0.05f;
        [Range(16, 512)] public int tileCells = 64;

        [Header("Mesh")]
        [Min(0f)] public float maxEdgeLength = 12f;
        [Range(0.1f, 10f)] public float maxEdgeError = 1.3f;
        [Min(0f)] public float minRegionArea = 0.64f;
        [Min(0f)] public float mergeRegionArea = 4f;
        [Range(3, 6)] public int vertsPerPolygon = 6;
        [Min(0f)] public float detailSampleDistance = 0.6f;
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
