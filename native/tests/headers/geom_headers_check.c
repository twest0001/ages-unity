/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* geom_headers_check.c - compile check for the geometry contract header.
 * Built as C11 and as C++17 (gcc, clang, MinGW) with -Wall -Wextra -Wpedantic
 * -Wpadded -Werror: any implicit padding or size drift fails the build. The
 * AGES_ASSERT_SIZE lines in the header pin every struct size.
 * Our own code. */
#include "ages/ages_geom.h" /* native/systems/geom/include */
#include <stddef.h>

/* 8-byte fields must sit on 8-byte offsets (ages_abi.h layout rule). */
#define CHECK_ALIGN8(T, f) AGES_STATIC_ASSERT(offsetof(T, f) % 8 == 0, #T "." #f " not 8-aligned")
CHECK_ALIGN8(ages_geom_report, counts);
CHECK_ALIGN8(ages_geom_exec, cancel);
CHECK_ALIGN8(ages_geom_mesh_desc, positions);
CHECK_ALIGN8(ages_geom_mesh_desc, groups);
CHECK_ALIGN8(ages_geom_export_counts, vertex_count);
CHECK_ALIGN8(ages_geom_mesh_out, source_triangle);
CHECK_ALIGN8(ages_geom_mesh_info, change_stamp);
CHECK_ALIGN8(ages_geom_mesh_check, area);
CHECK_ALIGN8(ages_geom_query_batch, world_from_mesh);
CHECK_ALIGN8(ages_geom_query_batch, output);
CHECK_ALIGN8(ages_geom_boolean_opts, transform_a);
CHECK_ALIGN8(ages_geom_boolean_opts, snap_tolerance);
CHECK_ALIGN8(ages_geom_self_union_opts, snap_tolerance);
CHECK_ALIGN8(ages_geom_plane_cut_opts, degenerate_edge_tol);
CHECK_ALIGN8(ages_geom_fill_holes_opts, developability_tolerance);
CHECK_ALIGN8(ages_geom_weld_opts, tolerance);
CHECK_ALIGN8(ages_geom_hull_opts, points);
CHECK_ALIGN8(ages_geom_hull_opts, skip_distance);
CHECK_ALIGN8(ages_geom_simplify_opts, max_error);
CHECK_ALIGN8(ages_geom_remesh_opts, target_edge_length);
CHECK_ALIGN8(ages_geom_marching_cubes_opts, grid);
CHECK_ALIGN8(ages_geom_solidify_opts, cell_size);
CHECK_ALIGN8(ages_geom_morphology_opts, distance);
CHECK_ALIGN8(ages_geom_sdf_opts, values);

int ages_geom_headers_check(void);
int ages_geom_headers_check(void)
{
    ages_geom_api g;
    g.size = (uint32_t)sizeof g;
    return (int)g.size + (int)ages_name_id("geom");
}
