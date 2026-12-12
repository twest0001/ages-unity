// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Developer/MeshUtilities/Private/MeshDistanceFieldUtilities.cpp
//             (BuildSignedDistanceField, FSparseMeshDistanceFieldAsyncTask::DoWork);
//           Engine/Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.cpp
//             (GenerateStratifiedUniformHemisphereSamples, bMostlyTwoSided);
//           Engine/Source/Runtime/Engine/Public/DistanceFieldAtlas.h (DistanceField constants, FSparseDistanceFieldMip);
//           Engine/Source/Runtime/Renderer/Private/DistanceFieldStreaming.cpp and
//             Engine/Shaders/Private/DistanceFieldStreaming.usf (wanted mips);
//           Engine/Source/Runtime/Renderer/Private/DistanceFieldObjectManagement.cpp (object record packing);
//           Engine/Source/Runtime/Renderer/Private/GlobalDistanceField.cpp (clipmaps, update frequency, page atlas size)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/* Internal interface between the sdf plugin (our code in native/systems/sdf/src/)
 * and the ported CPU algorithms (native/systems/sdf/epic/). Not part of the public
 * ABI and not parsed by gen_bindings.py; it compiles as C11 and C++17.
 *
 * Changes from UE: no UObject, engine maths, Embree, console variables or
 * centimetre literals. Geometry queries come through callbacks, so these files
 * know nothing about our acceleration structure. Every function is pure: no
 * allocation, no global state. */
#ifndef AGES_EPIC_SDF_EPIC_H
#define AGES_EPIC_SDF_EPIC_H

#include "ages/ages_sdf.h"

AGES_BEGIN_C

/* ---- bake (track A: epic/sdf_bake.cpp, epic/sdf_sampling.cpp) --------------- */
#define AGES_SDF_EPIC_DIRECTION_COUNT 98 /* 7x7 stratified per hemisphere */

/* UE's FRandomStream(0) stratified directions: upper hemisphere (+z), then a
 * second set mirrored to -z. Deterministic. */
void ages_sdf_epic_sample_directions(float out_directions[AGES_SDF_EPIC_DIRECTION_COUNT][3]);

typedef struct ages_sdf_epic_mip_layout {
    int32_t dims[3];                       /* bricks per axis */
    float volume_bounds_min[3];            /* bounds expanded by the object border, mesh-local */
    float volume_bounds_max[3];
    float trace_distance;                  /* narrow band, mesh-local units */
    float encode_scale;                    /* 2 * max encodable volume-space distance */
    float encode_bias;                     /* -max encodable volume-space distance */
    float volume_to_indirection_scale[3];  /* in bricks (UE stores virtual UV; see DESIGN 3.2) */
    float volume_to_indirection_add[3];
} ages_sdf_epic_mip_layout;

typedef struct ages_sdf_epic_layout {
    float bounds_min[3];                   /* padded (and two-sided expanded) mesh bounds */
    float bounds_max[3];
    float local_to_volume_scale;
    uint32_t _pad0;
    ages_sdf_epic_mip_layout mips[AGES_SDF_NUM_MIPS];
} ages_sdf_epic_layout;

/* `settings` is already validated and has every default filled in. */
ages_result ages_sdf_epic_plan_layout(const float mesh_min[3], const float mesh_max[3],
                                      const ages_sdf_bake_settings* settings, int32_t mostly_two_sided,
                                      ages_sdf_epic_layout* out);

typedef struct ages_sdf_epic_hit {
    uint32_t back_face;                    /* the ray left through the back of the triangle */
    uint32_t two_sided;
} ages_sdf_epic_hit;

typedef struct ages_sdf_epic_geometry {
    const void* user;
    /* Unsigned distance to the closest triangle, or any value > max_distance. */
    float (*closest_distance)(const void* user, const float point[3], float max_distance);
    /* Nearest hit of origin + t * dir for t in [0, 1]; nonzero when found. */
    int32_t (*first_hit)(const void* user, const float origin[3], const float dir[3], ages_sdf_epic_hit* out);
} ages_sdf_epic_geometry;

/* One brick cell. `directions` is the table above. Returns 1 and fills 512 bytes
 * when the brick must be stored, 0 when every voxel is at one end of the range. */
int32_t ages_sdf_epic_sample_brick(const ages_sdf_epic_layout* layout, uint32_t mip, const int32_t brick[3],
                                   const float directions[AGES_SDF_EPIC_DIRECTION_COUNT][3],
                                   const ages_sdf_epic_geometry* geometry,
                                   uint8_t out_voxels[AGES_SDF_BRICK_BYTES]);

/* ---- sampling (track A: epic/sdf_sampling.cpp) -------------------------------- */

/* One mip of a validated asset blob. */
typedef struct ages_sdf_epic_field {
    const ages_sdf_asset_mip* mip;
    const uint32_t* indirection;           /* dims.x * dims.y * dims.z entries */
    const uint8_t* bricks;                 /* brick_count * AGES_SDF_BRICK_BYTES */
} ages_sdf_epic_field;

/* UE SampleSparseMeshSignedDistanceField: volume-space distance at a volume-space
 * position (clamped to the field's box). */
float ages_sdf_epic_sample(const ages_sdf_epic_field* field, const float volume_position[3]);

/* UE DistanceToNearestSurfaceForObject: world distance from a volume-space
 * position to the instance's surface, at most max_distance. */
float ages_sdf_epic_object_distance(const ages_sdf_epic_field* field, const float volume_position[3],
                                    const float volume_extent[3], const float volume_to_world_scale[3],
                                    float max_distance);

/* ---- streaming and objects (track B: epic/sdf_streaming.cpp, sdf_objects.cpp) */

/* Resident mips an instance wants: 3 inside the box of clipmap_count/2 - 1,
 * 2 inside the outer clipmap's box, else 1. Boxes are centred on the camera. */
uint32_t ages_sdf_epic_wanted_mips(const float camera[3], float inner_half_extent, float outer_half_extent,
                                   const float bounds_center[3], const float bounds_extent[3]);

/* Fills world_to_volume, volume_to_world, volume_extent_bias and volume_scale
 * (info is the caller's). */
void ages_sdf_epic_pack_object(const ages_transform* mesh_to_world, const ages_sdf_asset_header* asset,
                               ages_sdf_gpu_object* out);

/* ---- global distance field (track B: epic/sdf_global.cpp) ------------------- */
uint32_t ages_sdf_epic_clipmap_resolution(uint32_t requested); /* up to a multiple of 4 * 7 */
float ages_sdf_epic_clipmap_half_extent(float view_distance, float distance_exponent, uint32_t clipmap_count,
                                        uint32_t clipmap);
/* UE GetUpdateFrequencyForClipmap: update when frame_index % frequency == phase. */
void ages_sdf_epic_update_frequency(uint32_t clipmap, uint32_t clipmap_count, uint32_t updates_per_frame,
                                    uint32_t* out_frequency, uint32_t* out_phase);
/* Instances smaller than this radius are left out of a clipmap. */
float ages_sdf_epic_min_object_radius(float voxel_size, float meters_per_unit);
/* Page atlas size in pages for the page table size, occupancy and cache layers. */
void ages_sdf_epic_page_atlas_size(uint32_t pages_per_edge, uint32_t clipmap_count, uint32_t layers,
                                   float occupancy, uint32_t out_pages[3]);

AGES_END_C

#endif /* AGES_EPIC_SDF_EPIC_H */
