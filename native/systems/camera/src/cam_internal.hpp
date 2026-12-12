// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The plugin context and its records, shared by the glue files (src/).
#ifndef AGES_CAMERA_INTERNAL_HPP
#define AGES_CAMERA_INTERNAL_HPP

#include <string.h>

#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"
#include "ages/epic/ages_camera_epic.h"
#include "src/cam_math.h"

namespace ages {
namespace camera {

constexpr uint32_t kResumeDone = 0xFFFFFFFFu; // ages_camera_epic_stack_run_persistent
constexpr uint32_t kLayers = 4;

// A registered set. `words` holds the cooked blob (8-byte aligned); `view` points into it.
struct SetRec {
    explicit SetRec(Host host) : words(host), hashes(host) {}
    uint64_t asset_id = 0;
    Array<uint64_t> words;
    Array<uint32_t> hashes;
    ages_camera_epic_set view = {};
};

struct ViewRec {
    ages_camera_view handle;
    ages_camera_view_desc desc;
    ages_vec3 control_rotation;
    uint32_t variable_count;
    ages_camera_epic_variable variables[AGES_CAMERA_MAX_VARIABLES];
    ages_camera_epic_stack* stacks[kLayers]; // allocated on first use
    ages_camera_context override_context;
    uint32_t override_rig;
    ages_camera_pose pose; // the last finished pose
    // frame
    ages_camera_pose work;
    float aspect;
    uint32_t frame_flags;
    uint32_t resume;
    uint32_t evaluated, resolved;
    ages_camera_epic_queries queries;
    uint32_t event_count;
    ages_camera_event events[AGES_CAMERA_MAX_EVENTS];
};

struct ContextRec {
    ages_camera_epic_context data; // data.targets / data.variables point below
    ages_camera_view view;
    ages_camera_target targets[AGES_CAMERA_MAX_TARGETS];
    ages_camera_epic_variable variables[AGES_CAMERA_MAX_VARIABLES];
};

struct ShakeRec {
    ages_camera_view view;
    ages_camera_epic_shake shake;
};

struct SourceRec {
    ages_camera_source_desc desc;
    ages_camera_epic_shake shake;       // advanced once per frame in frame_begin
    ages_camera_epic_shake_delta delta; // read by every view in resolve
    uint32_t active;
};

} // namespace camera
} // namespace ages

struct ages_plugin_ctx {
    explicit ages_plugin_ctx(ages::Host h)
        : host(h), sets(h), views(h), view_data(h), contexts(h), context_data(h), shakes(h), shake_data(h), sources(h),
          source_data(h), frame(h)
    {
        views.init(h, AGES_CAMERA_MAX_VIEWS);
        contexts.init(h, AGES_CAMERA_MAX_VIEWS * AGES_CAMERA_MAX_CONTEXTS);
        shakes.init(h, AGES_CAMERA_MAX_VIEWS * AGES_CAMERA_MAX_SHAKES);
        sources.init(h, AGES_CAMERA_MAX_SOURCES);
    }
    ~ages_plugin_ctx();
    void clear_state(); // everything but the registered sets

    ages::Host host;
    ages::Array<ages::camera::SetRec*> sets;
    ages::HandlePool views;
    ages::Array<ages::camera::ViewRec*> view_data;
    ages::HandlePool contexts;
    ages::Array<ages::camera::ContextRec*> context_data;
    ages::HandlePool shakes;
    ages::Array<ages::camera::ShakeRec> shake_data;
    ages::HandlePool sources;
    ages::Array<ages::camera::SourceRec> source_data;

    ages::Array<ages_camera_view> frame; // frame_begin's views, in its order
    float frame_dt = 0.0f;
    uint32_t in_frame = 0;
    uint64_t context_order = 0;
};

namespace ages {
namespace camera {

ViewRec* find_view(ages_plugin_ctx* ctx, ages_camera_view view);
ContextRec* find_context(ages_plugin_ctx* ctx, ages_camera_context context);
SetRec* find_set(ages_plugin_ctx* ctx, uint64_t asset_id);
const ages_camera_shake_desc* find_shake(const ages_camera_epic_set& set, uint32_t name);
void free_view(ages_plugin_ctx* ctx, uint32_t index);
ages_camera_epic_env make_env(ages_plugin_ctx* ctx);

extern const ages_camera_api kApi;

// cam_asset.cpp
ages_result AGES_CALL set_cook(ages_plugin_ctx*, const ages_camera_set_desc*, const ages_writer*);
ages_result AGES_CALL asset_register(ages_plugin_ctx*, uint64_t, ages_cview);
ages_result AGES_CALL asset_unregister(ages_plugin_ctx*, uint64_t);
// cam_view.cpp
ages_result AGES_CALL view_create(ages_plugin_ctx*, const ages_camera_view_desc*, ages_camera_view*);
ages_result AGES_CALL view_destroy(ages_plugin_ctx*, ages_camera_view);
ages_result AGES_CALL view_reset(ages_plugin_ctx*, ages_camera_view);
ages_result AGES_CALL view_activate_rig(ages_plugin_ctx*, ages_camera_view, ages_camera_context, uint32_t);
ages_result AGES_CALL view_deactivate_rig(ages_plugin_ctx*, ages_camera_view);
ages_result AGES_CALL view_set_control_rotation(ages_plugin_ctx*, ages_camera_view, const ages_vec3*);
ages_result AGES_CALL context_create(ages_plugin_ctx*, const ages_camera_context_desc*, ages_camera_context*);
ages_result AGES_CALL context_destroy(ages_plugin_ctx*, ages_camera_context);
ages_result AGES_CALL contexts_update(ages_plugin_ctx*, const ages_camera_context_input*, uint32_t);
ages_result AGES_CALL context_set_targets(ages_plugin_ctx*, ages_camera_context, const ages_camera_target*, uint32_t);
ages_result AGES_CALL variables_write(ages_plugin_ctx*, const ages_camera_variable_write*, uint32_t);
ages_result AGES_CALL shake_start(ages_plugin_ctx*, ages_camera_view, const ages_camera_shake_params*, ages_camera_shake*);
ages_result AGES_CALL shake_stop(ages_plugin_ctx*, ages_camera_shake, uint32_t);
ages_result AGES_CALL source_create(ages_plugin_ctx*, const ages_camera_source_desc*, ages_camera_source*);
ages_result AGES_CALL source_destroy(ages_plugin_ctx*, ages_camera_source);
ages_result AGES_CALL sources_update(ages_plugin_ctx*, const ages_camera_source_update*, uint32_t);
// cam_frame.cpp
ages_result AGES_CALL frame_begin(ages_plugin_ctx*, float, const ages_camera_frame_view*, uint32_t);
ages_result AGES_CALL evaluate_range(ages_plugin_ctx*, uint32_t, uint32_t);
ages_result AGES_CALL queries_read(ages_plugin_ctx*, uint32_t, ages_camera_query*, uint32_t, uint32_t*);
ages_result AGES_CALL queries_submit(ages_plugin_ctx*, const ages_camera_query_result*, uint32_t);
ages_result AGES_CALL resolve_range(ages_plugin_ctx*, uint32_t, uint32_t);
ages_result AGES_CALL frame_end(ages_plugin_ctx*, ages_camera_pose*, uint32_t, ages_camera_event*, uint32_t, uint32_t*);
// cam_state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx*, const ages_writer*);
ages_result AGES_CALL state_load(ages_plugin_ctx*, const void*, uint64_t);
// cam_debug.cpp
ages_result AGES_CALL poses_read(ages_plugin_ctx*, const ages_camera_view*, ages_camera_pose*, uint32_t);
ages_result AGES_CALL control_rotation_read(ages_plugin_ctx*, ages_camera_view, ages_vec3*);
ages_result AGES_CALL debug_stack(ages_plugin_ctx*, ages_camera_view, ages_camera_debug_entry*, uint32_t, uint32_t*);
ages_result AGES_CALL debug_framing(ages_plugin_ctx*, ages_camera_view, ages_camera_debug_framing*, uint32_t, uint32_t*);

} // namespace camera
} // namespace ages

#endif
