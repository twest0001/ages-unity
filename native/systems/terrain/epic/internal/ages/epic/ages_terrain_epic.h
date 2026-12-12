// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Landscape/Public/LandscapeDataAccess.h (height and normal encoding);
//           Engine/Source/Runtime/Landscape/Private/LandscapeEdit.cpp (heightmap and weightmap mips, normals,
//             collision samples, dominant layer);
//           Engine/Source/Runtime/Landscape/Private/LandscapeRender.cpp (LOD screen ratios, continuous LOD);
//           Engine/Source/Runtime/Engine/Private/SceneManagement.cpp (ComputeBoundsScreenRadiusSquared);
//           Engine/Source/Runtime/Landscape/Private/LandscapeGrass.cpp (grass builder and cell layout);
//           Engine/Source/Runtime/Core/Public/Math/RandomStream.h (FRandomStream);
//           Engine/Source/Runtime/Foliage/Private/ProceduralFoliageTile.cpp, ProceduralFoliageInstance.cpp,
//             ProceduralFoliageBroadphase.cpp, ProceduralFoliageSpawner.cpp, ProceduralFoliageComponent.cpp,
//             InstancedFoliage.cpp (simulation, tile composition, placement filters)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Internal contract of the ported CPU algorithms. Implemented in
// native/systems/terrain/epic/*.cpp (track A: data and LOD; track B: grass,
// foliage, random). Included only by that system's own sources.
//
// "Local frame" below is (right, forward, up) relative to the terrain origin, in
// host units. These functions never see world axes.
#ifndef AGES_TERRAIN_EPIC_H
#define AGES_TERRAIN_EPIC_H

#include "ages/ages_terrain.h"

AGES_BEGIN_C

/* ---- encoding (track A, epic/terrain_data.cpp) --------------------------- */

float    ages_terrain_epic_local_height(uint16_t value, float height_step);
uint16_t ages_terrain_epic_tex_height(float height, float height_step); /* rounds and clamps */
/* RGBA8 texel: height high, height low, normal.right, normal.forward (n * 127.5 + 127.5, truncated). */
void     ages_terrain_epic_pack_texel(uint16_t height, float normal_right, float normal_forward, uint8_t out_rgba[4]);

/* Unit face normals (right, forward, up), from heights in host units,
 * of the two triangles of one quad, split from (0,0) to (1,1). Vertex normals
 * are the sum over adjacent faces, both faces counting for (0,0) and (1,1),
 * face a for (1,0) and face b for (0,1). */
void     ages_terrain_epic_quad_normals(float h00, float h10, float h01, float h11,
                                        float spacing_right, float spacing_forward,
                                        float out_a[3], float out_b[3]);

/* One subsection square, level L-1 (src_verts per side) to level L
 * (src_verts / 2): mip vertex positions are resampled so both borders stay put. */
void     ages_terrain_epic_mip_u16(const uint16_t* src, uint32_t src_verts, uint32_t src_stride, uint16_t* dst, uint32_t dst_stride);
void     ages_terrain_epic_mip_u8(const uint8_t* src, uint32_t src_verts, uint32_t src_stride, uint8_t* dst, uint32_t dst_stride);

/* Dominant layer of one collision sample, AGES_TERRAIN_UNPAINTED_MATERIAL when
 * every weight is 0, or AGES_TERRAIN_HOLE_MATERIAL when visibility passes the
 * threshold. weights holds one value per layer. */
uint8_t  ages_terrain_epic_dominant_layer(const uint8_t* weights, uint32_t layer_count, uint8_t visibility);

/* ---- level of detail (track A, epic/terrain_lod.cpp) ---------------------- */

typedef struct ages_terrain_epic_lod {
    float   lod0_screen_size_sq;
    float   lod1_screen_size_sq;
    float   one_plus_distribution_sq;
    float   last_lod_screen_size_sq;
    int32_t last_lod;
    int32_t forced_lod;                    /* -1 = off */
} ages_terrain_epic_lod;

void  ages_terrain_epic_lod_init(const ages_terrain_lod_settings* settings, uint32_t lod_count, ages_terrain_epic_lod* out);
/* UE ComputeBoundsScreenRadiusSquared, perspective views. min_distance_sq is 1 cm^2 in host units. */
float ages_terrain_epic_screen_radius_sq(float radius, float distance_sq, float screen_multiple, float min_distance_sq);
float ages_terrain_epic_lod_from_screen_size(const ages_terrain_epic_lod* lod, float screen_size_sq);

/* ---- random (track B, epic/terrain_random.cpp) ----------------------------- */

typedef struct ages_terrain_epic_random { uint32_t seed; } ages_terrain_epic_random;
void     ages_terrain_epic_random_init(ages_terrain_epic_random* r, int32_t seed);
uint32_t ages_terrain_epic_random_uint(ages_terrain_epic_random* r);
float    ages_terrain_epic_random_fraction(ages_terrain_epic_random* r); /* [0, 1) */

/* ---- grass (track B, epic/terrain_grass.cpp) -------------------------------- */

#define AGES_TERRAIN_EPIC_GRASS_MAX_PER_COMPONENT 65536u /* UE grass.MaxInstancesPerComponent */
#define AGES_TERRAIN_EPIC_GRASS_SCRATCH 7u

/* Extents in metres. Cells per component side (1..16) and the square root of the
 * instance bound of one cell. */
void ages_terrain_epic_grass_layout(float extent_right_m, float extent_forward_m, float density_per_100m2,
                                    uint32_t* out_sqrt_subsections, uint32_t* out_sqrt_max_per_cell);

typedef struct ages_terrain_epic_grass_input {
    const ages_terrain_grass_variety* variety;
    const uint16_t* heights;               /* whole grid */
    const uint8_t*  weights;               /* whole grid, the variety's layer plane */
    const uint8_t*  visibility;            /* whole grid or null */
    uint32_t grid_x, grid_y;
    float    spacing_right, spacing_forward, height_step;
    float    cell_min_right, cell_min_forward;   /* local frame */
    float    cell_extent_right, cell_extent_forward;
    uint32_t sqrt_max;                     /* candidates = sqrt_max^2 */
    uint32_t halton_base;                  /* 0 = jittered grid */
    int32_t  seed;
    const ages_terrain_box* exclusions;    /* LOCAL frame: x right, y forward, z up */
    uint32_t exclusion_count;
    uint32_t reserved;                     /* alignment; 0 */
    float* scratch;                        /* sqrt_max^2 * SCRATCH floats; unused with halton_base */
} ages_terrain_epic_grass_input;

typedef struct ages_terrain_epic_placement {
    float position[3];                     /* local frame */
    float normal[3];                       /* local frame; (0,0,1) when not aligning */
    float yaw;                             /* about up, radians, before alignment */
    float scale[3];                        /* right, forward, up */
} ages_terrain_epic_placement;

/* Writes at most capacity placements; returns the number written. Deterministic. */
uint32_t ages_terrain_epic_grass_build(const ages_terrain_epic_grass_input* in,
                                       ages_terrain_epic_placement* out, uint32_t capacity);

/* ---- foliage (track B, epic/terrain_foliage.cpp) ----------------------------- */

/* UE draws tile seeds as FRand() * RAND_MAX, which differs per platform; we fix it. */
#define AGES_TERRAIN_EPIC_RAND_MAX 2147483647

/* Run the simulation of one unique tile. *out_seeds comes from host->mem_alloc
 * (AGES_MEM_TEMP); the caller frees it. Safe on any thread. */
ages_result ages_terrain_epic_foliage_tile(const ages_host_api* host,
                                           const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                           const ages_terrain_foliage_sim_desc* sim, float min_distance_unit,
                                           uint32_t tile_index, int32_t tile_seed,
                                           ages_terrain_foliage_seed** out_seeds, uint32_t* out_count);

/* UE's per-tile seeds for the spawner's random seed. */
void ages_terrain_epic_foliage_tile_seeds(int32_t random_seed, uint32_t count, int32_t* out);

/* UE GetRandomTile: which unique tile fills grid tile (x, y). */
uint32_t ages_terrain_epic_foliage_tile_at(int32_t x, int32_t y, uint32_t unique_tiles);

/* Compose one placed tile from its own seeds and the overlap strips of its
 * right, forward and forward-right neighbours (parts[0..3]; null parts are
 * skipped), resolving domination. out may be null to count. */
ages_result ages_terrain_epic_foliage_compose(const ages_host_api* host,
                                              const ages_terrain_foliage_type_desc* types, uint32_t type_count,
                                              const ages_terrain_foliage_sim_desc* sim,
                                              const ages_terrain_foliage_seed* const parts[4], const uint32_t counts[4],
                                              int first_column, int first_row, /* UE keeps their outer border */
                                              ages_terrain_foliage_seed* out, uint32_t capacity, uint32_t* out_count);

/* Placement filters: slope (radians), height, layer weights (0..1). */
int ages_terrain_epic_foliage_passes(const ages_terrain_foliage_type_desc* type, float slope, float height,
                                     float layer_weight, float exclusion_weight);

AGES_END_C

#endif /* AGES_TERRAIN_EPIC_H */
