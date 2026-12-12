// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The exported descriptor, the context's life and the function table.
#include <string.h>

#include "src/vsm_context.h"

#ifndef AGES_BUILD_ID
#define AGES_BUILD_ID __DATE__ " " __TIME__
#endif

ages_plugin_ctx::ages_plugin_ctx(ages::Host h)
    : host(h), space(h.space()), light_pool(h, ages::vsm::kMaxLights), view_pool(h, ages::vsm::kMaxViews),
      caster_pool(h, ages::vsm::kMaxCasters), lights(h), views(h), casters(h), pairs(h), marked(h), bindings(h),
      record_ids(h), records(h), next_data(h), raster_views(h), dynamic_words(h)
{
    entries.init(h);
    work.events.init(h);
    work.targets.init(h);
    work.scratch.init(h);
    work.counts.init(h);
}

namespace ages {
namespace vsm {

void reset_state(ages_plugin_ctx* ctx)
{
    ctx->entries.clear();
    ctx->light_pool.clear();
    ctx->view_pool.clear();
    ctx->caster_pool.clear();
    ctx->lights.clear();
    ctx->views.clear();
    ctx->casters.clear();
    ctx->pairs.clear();
    ctx->marked.clear();
    ctx->bindings.clear();
    ctx->record_ids.clear();
    ctx->records.clear();
    ctx->next_data.clear();
    ctx->raster_views.clear();
    ctx->dynamic_words.clear();
    ctx->work.events.clear();
    ctx->work.targets.clear();
    ctx->work.scratch.clear();
    ctx->work.counts.clear();
    ctx->work.max_per_event = ctx->work.end_bound = 0;
    ctx->dynres = DynamicResolution{0.0f, 0};
    ctx->frame_number = 0;
    ctx->has_prev_data = 0;
    ctx->drop_all = 0;
    ctx->reported_generation = 0;
    ctx->needs = ResourceNeeds{0, 0, 0};
    memset(&ctx->resources, 0, sizeof ctx->resources);
    ctx->last_feedback_frame = 0;
    ctx->last_free_pages = 0;
    ctx->last_overflow_flags = 0;
    memset(ctx->last_stats, 0, sizeof ctx->last_stats);
    ctx->stage = kIdle;
    ctx->params = SetupParams{};
    ctx->prev_data = 0;
    ctx->outputs_valid = 0;
    memset(&ctx->info, 0, sizeof ctx->info);
    memset(&ctx->constants, 0, sizeof ctx->constants);
    default_config(ctx->space, &ctx->config);
    refresh_resources(ctx);
}

namespace {

ages_result AGES_CALL init(const ages_host_api* host, ages_plugin_ctx** out_ctx)
{
    if (!out_ctx) return AGES_ERR_INVALID_ARG;
    *out_ctx = nullptr;
    if (!host || host->size < sizeof(ages_host_api) || !host->mem_alloc || !host->mem_free || !host->space ||
        !(host->space->meters_per_unit > 0.0f && host->space->meters_per_unit < 1e6f))
        return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = Host(host).create<ages_plugin_ctx>(Host(host));
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    reset_state(ctx);
    *out_ctx = ctx;
    return AGES_OK;
}

void AGES_CALL shutdown(ages_plugin_ctx* ctx)
{
    if (!ctx) return;
    const Host host = ctx->host;
    host.destroy(ctx);
}

ages_result AGES_CALL query(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    if (!ctx || !key || !out_value) return AGES_ERR_INVALID_ARG;
    if (!strcmp(key, "gpu_format")) *out_value = AGES_VSM_GPU_FORMAT;
    else if (!strcmp(key, "projection_record_size")) *out_value = AGES_VSM_PROJECTION_RECORD_SIZE;
    else if (!strcmp(key, "frame_constant_words")) *out_value = AGES_VSM_FRAME_CONSTANT_WORDS;
    else if (!strcmp(key, "max_full_shadow_maps")) *out_value = pool_layout(ctx->config).max_full_maps;
    else if (!strcmp(key, "max_single_page_maps")) *out_value = AGES_VSM_MAX_SINGLE_PAGE_MAPS;
    else if (!strcmp(key, "max_clipmap_levels")) *out_value = kMaxMapsPerEntry;
    else return AGES_ERR_NOT_FOUND;
    return AGES_OK;
}

}  // namespace

const ages_vsm_api kApi = {
    sizeof(ages_vsm_api),
    AGES_VSM_API_MINOR,
    config_defaults,
    set_config,
    get_config,
    get_resource_desc,
    light_create,
    light_update,
    light_destroy,
    view_create,
    view_update,
    view_destroy,
    caster_create,
    caster_update,
    caster_notify,
    caster_destroy,
    begin_frame,
    invalidation_begin,
    invalidation_range,
    invalidation_end,
    setup_lights_range,
    commit_setup,
    get_light_bindings,
    get_projection_records,
    get_next_data,
    get_raster_views,
    get_frame_constants,
    get_dynamic_primitive_bits,
    end_frame,
    submit_feedback,
    get_stats,
    invalidate_all,
    debug_dump,
};

namespace {

// AGES_VSM_TEST_STATE_SCHEMA builds the test-only ages_vsm_schema2 image
// (tests/swap_refusal.cpp): it writes schema 2 and claims to read 1, but its
// state_load reads only 2, like a format change that forgot its migration.
#ifdef AGES_VSM_TEST_STATE_SCHEMA
#define VSM_DESC_SCHEMA AGES_VSM_TEST_STATE_SCHEMA
#else
#define VSM_DESC_SCHEMA AGES_VSM_STATE_SCHEMA
#endif

const ages_plugin_desc kDesc = {
    sizeof(ages_plugin_desc),
    AGES_PLUGIN_DESC_VERSION,
    AGES_ABI_MAJOR,
    AGES_ABI_MINOR,
    AGES_VSM_NAME,
    AGES_BUILD_ID,
    AGES_VSM_API_MAJOR,
    AGES_VSM_API_MINOR,
    VSM_DESC_SCHEMA,
    AGES_VSM_STATE_SCHEMA,
    AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT,
    init,
    shutdown,
    state_save,
    state_load,
    query,
    &kApi,
};

}  // namespace
}  // namespace vsm
}  // namespace ages

AGES_PLUGIN_ENTRY(vsm) { return host_abi_major == AGES_ABI_MAJOR ? &ages::vsm::kDesc : nullptr; }
