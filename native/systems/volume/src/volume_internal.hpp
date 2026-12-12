// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The seam between the volume tracks (docs/systems/volume/tracks/COMMON.md).
// Lead-owned: ask for changes, with the diff. Everything is plain data or ages
// containers, so the state blob can be written field by field.
//
// Owners of the functions declared here:
//   A  volume_asset.cpp, volume_builder.cpp, volume_pool.cpp
//   B  volume_frame.cpp
//   C  volume_plugin.cpp, volume_state.cpp, volume_validate.cpp
#ifndef AGES_VOLUME_INTERNAL_HPP
#define AGES_VOLUME_INTERNAL_HPP

#include <stddef.h>
#include <string.h>

#include "ages/ages_volume.h"
#include "ages/core/core.hpp"

namespace ages {
namespace volume {

using ::ages::Array;
using ::ages::BlobReader;
using ::ages::BlobWriter;
using ::ages::HandlePool;
using ::ages::HashMap64;
using ::ages::Host;

constexpr uint32_t kNone = 0xFFFFFFFFu;

// ---- assets (context-wide, A) ------------------------------------------------
struct Asset {
    uint64_t id;                       // host-chosen
    ages_volume_asset_info info;
    uint8_t* metadata;                 // owned copy of the prefix, AGES_MEM_ASSET
    uint32_t users;                    // bindings in all worlds
};

// ---- pools and residency (per world, A) --------------------------------------
enum SlotState : uint32_t {
    kSlotFree = 0,
    kSlotRequested = 1,                // reserved, waiting for stream_complete
    kSlotResident = 2,
    kSlotEvicting = 3,                 // removal not yet collected; not reusable
};

struct Slot {
    uint64_t asset_id;
    uint64_t content_hash;
    uint64_t request_id;
    uint32_t frame;
    uint32_t tile;                     // index in the frame's tile directory
    uint32_t state;                    // SlotState
    uint32_t pinned;
    uint32_t last_used;                // world frame counter
    uint32_t _pad0;
};

struct Pool {
    ages_volume_pool_desc desc;
    Array<Slot> slots;                 // tiles[0] * tiles[1] * tiles[2], x fastest
    uint32_t used;
    uint32_t pinned;
};

// One (asset, pool) pair of a world, with the page ranges of its frames.
struct Binding {
    uint64_t asset_id;
    uint64_t pool;                     // ages_volume_pool id
    uint32_t refs;                     // instances
    uint32_t _pad0;
    Array<uint32_t> frame_base;        // per frame: page buffer index of mip 0, or kNone
};

struct Demand {
    uint32_t binding;
    uint32_t frame;
    uint32_t finest_mip;               // this mip and all coarser ones
    float    priority;                 // higher first
};

// ---- instances, views, lighting cache ----------------------------------------
struct Instance {
    ages_volume_instance_desc desc;    // validated and clamped
    uint32_t binding;                  // index into World::bindings
    uint32_t _pad0;
};

struct View {
    ages_volume_view_desc desc;
    uint32_t frames_built;
    uint32_t march_width;
    uint32_t march_height;
    uint32_t _pad0;
    float  prev_cr_to_clip[16];
    double prev_camera[3];
    float  prev_jitter[2];
};

struct CacheRegion {                   // B; not saved, rebuilt after a load
    uint64_t instance;
    uint64_t key;                      // light, material, frame and residency hash
    uint32_t origin[3];
    uint32_t size[3];
    uint32_t next_slice;               // == size[2] when up to date
    uint32_t valid;                    // a full pass has been written to this cell
    uint32_t last_used;                // world frame counter
    uint32_t _pad0;
};

struct World {
    ages_volume_world_desc desc;
    ages_volume_quality quality;
    uint32_t frame;                    // advanced by stream_update
    uint32_t cache_layout_dirty;
    uint64_t next_request_id;
    uint64_t bytes_requested_total;
    uint32_t evictions_last_update;
    uint32_t _pad0;

    HandlePool instance_ids;
    Array<Instance> instances;         // by HandlePool::index
    HandlePool view_ids;
    Array<View> views;
    HandlePool pool_ids;
    Pool pools[AGES_VOLUME_MAX_POOLS]; // by HandlePool::index

    Array<Binding*> bindings;          // null = free entry
    Array<uint32_t> page_values;       // CPU mirror of the host page buffer
    Array<uint32_t> page_dirty;        // indices to emit, in order
    Array<uint8_t>  page_is_dirty;
    Array<Demand>   demand;            // since the last stream_update
    Array<CacheRegion> cache_regions;
};

struct Builder;                        // defined in volume_builder.cpp

struct Context {
    Host host;
    HashMap64 asset_index;             // asset id -> index in `assets`
    Array<Asset*> assets;              // null = free entry
    HandlePool world_ids;
    Array<World*> worlds;              // by HandlePool::index
    HandlePool builder_ids;
    Array<Builder*> builders;
};

// ---- C: validation -----------------------------------------------------------
bool is_finite(const float* values, uint32_t count);
bool is_finite(const double* values, uint32_t count);
// size >= min_size and version known; copies min(size, sizeof) over the defaults.
ages_result copy_block(void* dst, uint32_t dst_size, const void* src, uint32_t min_size, uint32_t version);
ages_result world_get(Context& c, ages_volume_world id, World** out);

// ---- A: assets and builder ---------------------------------------------------
ages_result asset_register(Context& c, uint64_t id, const ages_cview& metadata);
ages_result asset_unregister(Context& c, uint64_t id);
const Asset* asset_find(const Context& c, uint64_t id);
void assets_clear(Context& c);
ages_result builder_create(Context& c, const ages_volume_builder_desc& desc, ages_volume_builder* out);
ages_result builder_destroy(Context& c, ages_volume_builder id);
ages_result builder_add_voxels(Context& c, ages_volume_builder id, uint32_t frame, uint32_t texture,
                               const ages_volume_box& box, const ages_cview& voxels);
ages_result builder_finish(Context& c, ages_volume_builder id, const ages_writer& out);
void builders_clear(Context& c);

// ---- A: pools, bindings, streaming -------------------------------------------
ages_result pool_create(Context& c, World& w, const ages_volume_pool_desc& desc, ages_volume_pool* out);
ages_result pool_destroy(Context& c, World& w, ages_volume_pool pool);
ages_result pool_info(const World& w, ages_volume_pool pool, ages_volume_pool_info* out);
// Finds a pool with matching formats and a binding (ref counted).
ages_result binding_acquire(Context& c, World& w, uint64_t asset_id, uint32_t* out_binding);
void binding_release(Context& c, World& w, uint32_t binding);
// Reserves the frame's page range if needed. out_base[m] for m >= mip_count is 0.
ages_result binding_page_bases(Context& c, World& w, uint32_t binding, uint32_t frame,
                               uint32_t out_base[AGES_VOLUME_MAX_MIPS]);
bool binding_roots_resident(const Context& c, const World& w, uint32_t binding, uint32_t frame);
bool demand_add(World& w, const Demand& demand);
ages_result stream_update(Context& c, World& w, const ages_view& out_requests, uint32_t* out_count);
ages_result stream_complete(Context& c, World& w, const ages_volume_load_result* results, uint32_t count);
ages_result collect_page_updates(World& w, const ages_view& out_updates, uint32_t* out_count, uint32_t* out_remaining);
void world_release_streaming(Context& c, World& w);
// VOLP chunk: pool ids, descs and slot tables. Save writes requested and
// evicting slots as free. Load checks every index and frees slots whose asset is
// missing or has another content hash. Load order: VOLW, VOLP, VOLI (C acquires
// the bindings again), VOLV; then C calls pools_rebuild_pages, which reserves
// page ranges, rebuilds the mirror and marks all of it dirty.
bool pools_save(const World& w, BlobWriter& out);
ages_result pools_load(Context& c, World& w, BlobReader& in);
ages_result pools_rebuild_pages(Context& c, World& w);

// ---- B: quality, frame, lighting cache ---------------------------------------
ages_result quality_preset(int32_t preset, ages_volume_quality* out);
void quality_clamp(ages_volume_quality& quality);
ages_result view_build_frame(Context& c, World& w, View& view, const ages_volume_frame_input& input,
                             ages_volume_frame_output* out, ages_volume_gpu_view* out_view,
                             const ages_view& out_instances, const ages_view& out_lights,
                             const ages_view& out_cache_updates);
void frame_forget_instance(World& w, uint64_t instance);

}  // namespace volume
}  // namespace ages

#endif
