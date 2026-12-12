// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The library context and the entry points behind the function table.
#ifndef AGES_VSM_CONTEXT_H
#define AGES_VSM_CONTEXT_H

#include "ages/core/handle_pool.hpp"
#include "epic/vsm_array.h"
#include "epic/vsm_invalidation.h"

namespace ages {
namespace vsm {

constexpr uint32_t kMaxLights = 1u << 16;
constexpr uint32_t kMaxViews = 1u << 12;
constexpr uint32_t kMaxCasters = 1u << 22;
constexpr uint32_t kMaxPairs = 1u << 16;
constexpr uint32_t kMaxCasterInstances = 1u << 24;
constexpr double kMaxCoordinate = 1e12;
constexpr uint32_t kNotRun = 0xFFFFFFFFu;

enum Stage : uint32_t { kIdle, kBegun, kPreOpen, kPreDone, kPostOpen, kPostDone, kCommitted };

// One entry of frame_desc.pairs.
struct Pair {
    uint64_t view;
    uint64_t light;
    CacheEntry* entry;
    uint32_t primary; // the pair that sets up and renders the entry
    uint32_t done;
    uint32_t min_mip;
    uint32_t first_raster_view;
    uint32_t raster_view_count;
};

struct MarkedCaster {
    uint32_t slot;
    uint32_t generation;
};

struct PhaseWork {
    Array<InvalidationEvent> events;
    Array<InvalidationTarget> targets;
    Array<ages_vsm_invalidation_item> scratch; // each event's items at its offset
    Array<uint32_t> counts;                    // items per event, kNotRun until computed
    uint32_t max_per_event;
    uint32_t end_bound;
};

}  // namespace vsm
}  // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h);
    ~ages_plugin_ctx() = default;

    ages::Host host;
    ages_space space;
    ages_vsm_config config;

    ages::HandlePool light_pool, view_pool, caster_pool;
    ages::Array<ages::vsm::Light> lights; // indexed by handle slot
    ages::Array<ages::vsm::View> views;
    ages::Array<ages::vsm::Caster> casters;

    ages::vsm::EntryList entries;
    ages::vsm::DynamicResolution dynres;

    // Carried between frames.
    uint32_t frame_number;
    uint32_t has_prev_data; // the GPU holds last frame's pages
    uint32_t drop_all;      // forget them at the next begin_frame
    uint32_t reported_generation;
    ages::vsm::ResourceNeeds needs;
    ages_vsm_resource_desc resources;

    // Last feedback, for get_stats.
    uint32_t last_feedback_frame;
    int32_t last_free_pages;
    uint32_t last_overflow_flags;
    uint32_t last_stats[AGES_VSM_STAT_WORDS];

    // The open frame.
    ages::vsm::Stage stage;
    ages::vsm::SetupParams params;
    uint32_t prev_data;
    uint32_t outputs_valid;
    ages::Array<ages::vsm::Pair> pairs;
    ages::vsm::PhaseWork work;
    ages::Array<ages::vsm::MarkedCaster> marked;

    // Outputs of commit_setup.
    ages_vsm_frame_info info;
    ages::Array<ages_vsm_light_binding> bindings;
    ages::Array<uint32_t> record_ids;
    ages::Array<ages::vsm::ProjectionRecord> records;
    ages::Array<ages_vsm_next_data> next_data;
    ages::Array<ages_vsm_raster_view> raster_views;
    ages::Array<uint32_t> dynamic_words;
    ages_vsm_frame_constants constants;
};

namespace ages {
namespace vsm {

// vsm_config.cpp
void default_config(const ages_space& space, ages_vsm_config* out);
bool valid_config(const ages_vsm_config& c);
// Recomputes ctx->resources from the config and the high-water needs.
void refresh_resources(ages_plugin_ctx* ctx);

// vsm_objects.cpp
bool valid_light_desc(const ages_vsm_light_desc& d);
bool valid_view_desc(const ages_vsm_view_desc& d);
bool valid_caster_desc(const ages_vsm_caster_desc& d);
// A handle the API still accepts (destroyed casters wait for the PRE phase).
bool live_caster(const ages_plugin_ctx* ctx, uint64_t id);
void drop_dead_entries(ages_plugin_ctx* ctx);
// Back to the state of a fresh context.
void reset_state(ages_plugin_ctx* ctx);

// Function table (vsm_objects.cpp, vsm_config.cpp, vsm_frame.cpp, vsm_state.cpp, vsm_debug.cpp).
extern const ages_vsm_api kApi;
#define AGES_VSM_FN(name, ...) ages_result AGES_CALL name(ages_plugin_ctx* ctx, ##__VA_ARGS__)
AGES_VSM_FN(config_defaults, ages_vsm_config* out);
AGES_VSM_FN(set_config, const ages_vsm_config* config);
AGES_VSM_FN(get_config, ages_vsm_config* out);
AGES_VSM_FN(get_resource_desc, ages_vsm_resource_desc* out);
AGES_VSM_FN(light_create, const ages_vsm_light_desc* desc, ages_vsm_light* out);
AGES_VSM_FN(light_update, ages_vsm_light light, const ages_vsm_light_desc* desc);
AGES_VSM_FN(light_destroy, ages_vsm_light light);
AGES_VSM_FN(view_create, const ages_vsm_view_desc* desc, ages_vsm_view* out);
AGES_VSM_FN(view_update, ages_vsm_view view, const ages_vsm_view_desc* desc);
AGES_VSM_FN(view_destroy, ages_vsm_view view);
AGES_VSM_FN(caster_create, const ages_vsm_caster_desc* descs, uint32_t count, ages_vsm_caster* out);
AGES_VSM_FN(caster_update, const ages_vsm_caster* casters, const ages_vsm_caster_desc* descs, uint32_t count);
AGES_VSM_FN(caster_notify, const ages_vsm_caster_event* events, uint32_t count);
AGES_VSM_FN(caster_destroy, const ages_vsm_caster* casters, uint32_t count);
AGES_VSM_FN(begin_frame, const ages_vsm_frame_desc* desc, ages_vsm_frame_info* out);
AGES_VSM_FN(invalidation_begin, int32_t phase, ages_vsm_invalidation_info* out);
AGES_VSM_FN(invalidation_range, int32_t phase, uint32_t begin, uint32_t end, uint32_t worker_index,
            const ages_view* out_items, uint32_t* out_count);
AGES_VSM_FN(invalidation_end, int32_t phase, ages_view out_items, uint32_t* out_count);
AGES_VSM_FN(setup_lights_range, uint32_t begin, uint32_t end, uint32_t worker_index);
AGES_VSM_FN(commit_setup, ages_vsm_frame_info* out);
AGES_VSM_FN(get_light_bindings, ages_view out, uint32_t* out_count);
AGES_VSM_FN(get_projection_records, ages_view out_ids, ages_view out_records, uint32_t* out_count);
AGES_VSM_FN(get_next_data, ages_view out, uint32_t* out_count);
AGES_VSM_FN(get_raster_views, ages_view out, uint32_t* out_count);
AGES_VSM_FN(get_frame_constants, ages_vsm_frame_constants* out);
AGES_VSM_FN(get_dynamic_primitive_bits, ages_view out_words, uint32_t* out_count);
AGES_VSM_FN(end_frame);
AGES_VSM_FN(submit_feedback, const ages_vsm_gpu_feedback* feedback);
AGES_VSM_FN(get_stats, ages_vsm_stats* out);
AGES_VSM_FN(invalidate_all);
AGES_VSM_FN(debug_dump, const ages_writer* out);
#undef AGES_VSM_FN

ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t blob_size);

}  // namespace vsm
}  // namespace ages

#endif
