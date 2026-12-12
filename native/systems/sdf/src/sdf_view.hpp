// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Track B: what one view owns (brick atlas residency, clipmap page tables) and
// the plan of one frame.
#ifndef AGES_SDF_VIEW_HPP
#define AGES_SDF_VIEW_HPP

#include "ages/core/dmath.hpp"
#include "ages/epic/ages_sdf_epic.h"
#include "sdf_internal.hpp"

namespace ages::sdf {

// ---- atlas (sdf_atlas.cpp) ----------------------------------------------------
struct MeshResidency {
    uint32_t resident;  // mips in the atlas, counted from the coarsest: 0..3
    uint32_t wanted;
    uint32_t gained;    // a finer mip arrived in this plan: recomposite around its users
    uint32_t word_offset[AGES_SDF_NUM_MIPS];
    uint32_t word_count[AGES_SDF_NUM_MIPS];
    uint32_t brick_count[AGES_SDF_NUM_MIPS];
    uint32_t* bricks[AGES_SDF_NUM_MIPS];  // atlas brick of each stored brick
};

struct WordRange {
    uint32_t offset, count;
};

struct Atlas {
    uint32_t xy, z;                    // size in bricks
    uint32_t words;                    // indirection buffer length
    Array<uint32_t> free_bricks;       // LIFO of linear brick indices
    Array<WordRange> free_words;       // sorted, merged
    Array<MeshResidency> meshes;       // indexed by mesh slot
    uint32_t pending_bricks;           // wanted but not uploaded in the last plan
};

struct Upload {
    ages_sdf_brick_upload record;
    const uint8_t* source;             // AGES_SDF_BRICK_BYTES in a mesh blob
};

struct Plan {
    Array<ages_sdf_gpu_object> objects;
    Array<ages_sdf_gpu_asset_mip> asset_mips;
    Array<ages_sdf_word_write> indirection;
    Array<Upload> uploads;
    Array<ages_sdf_word_write> table;
    Array<ages_sdf_page_job> jobs;
    Array<uint32_t> page_objects;
    ages_sdf_gpu_constants constants;
    uint32_t clipmap_mask;
};

struct Clipmap {
    int32_t center[3];                 // in pages
    uint32_t valid;
};

struct View {
    ages_sdf_view_desc desc;
    uint32_t resolution;               // voxels per clipmap edge
    uint32_t pages_per_edge;
    uint32_t layers;                   // 2: mostly static + full; 1: full only
    uint32_t atlas_pages[3];
    uint32_t max_pages;
    Atlas atlas;
    Clipmap clipmaps[AGES_SDF_MAX_CLIPMAPS];
    Array<uint8_t> dirty;              // per clipmap and page: 1 static layer, 2 full layer
    Array<uint32_t> table;             // page index per layer, clipmap and page
    Array<uint32_t> free_pages;
    Plan plan;
    uint32_t planned;
    uint32_t write_whole_table;
    uint64_t planned_serial;
    uint32_t frame_index;
    uint32_t failed_pages;
};

bool atlas_init(Atlas& atlas, Host host, uint32_t xy, uint32_t z);
void atlas_reset(Atlas& atlas, Host host);              // forget everything resident
void atlas_release_mesh(Atlas& atlas, Host host, uint32_t mesh_slot);
// Decides residency and fills plan.indirection, plan.uploads and plan.asset_mips.
ages_result atlas_plan(View& view, Host host, const Scene& scene, const float camera[3], Plan& plan);

// ---- clipmaps (sdf_clipmap.cpp) ----------------------------------------------
bool clipmap_init(View& view);
void clipmap_reset(View& view);
void clipmap_mark(View& view, const Box& box);
float clipmap_half_extent(const View& view, uint32_t clipmap);
// Scrolls the clipmaps due this frame and plans their dirty pages. `object_of_slot`
// maps an instance slot to its index in plan.objects.
bool clipmap_plan(View& view, Host host, const Scene& scene, const float camera[3], bool full,
                  const Array<uint32_t>& object_of_slot, Plan& plan);

}  // namespace ages::sdf

#endif
