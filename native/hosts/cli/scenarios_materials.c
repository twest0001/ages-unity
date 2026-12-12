/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* 1000 material instances of car paint and rusted metal, a slice animated each
 * frame. The trace holds the parameter blocks of the slice, which must not
 * change across a hot-swap. Dirty flags are drained but not traced: a new image
 * marks every instance dirty so that the host uploads it again. */
#include "ages/ages_materials.h"
#include "scenarios.h"

#include <string.h>

enum { INSTANCES = 1000, SLICE = 50 };
enum { LAYER_PAINT = 1, LAYER_FLAKES = 2, LAYER_COAT = 3, LAYER_RUST = 4 };
enum { BLEND_FLAKES = 10, BLEND_RUST = 11 };
enum { MATERIAL_CAR = 100, MATERIAL_RUSTED = 101 };

typedef struct materials_state {
    ages_mat_instance instances[INSTANCES];
} materials_state;

static ages_result layer(const ages_materials_api* api, ages_plugin_ctx* ctx, uint32_t id, uint32_t flags,
                         uint32_t attr, float x, float y, float z)
{
    ages_mat_attr_value value;
    ages_mat_layer_desc d;
    memset(&value, 0, sizeof value);
    memset(&d, 0, sizeof d);
    value.attr = attr;
    value.value.x = x;
    value.value.y = y;
    value.value.z = z;
    d.size = sizeof d;
    d.version = AGES_MAT_LAYER_DESC_VERSION;
    d.flags = flags;
    d.attr_count = 1;
    d.attrs = &value;
    d.uv_scale[0] = d.uv_scale[1] = 1.0f;
    return api->layer_set(ctx, id, &d);
}

static ages_result blend(const ages_materials_api* api, ages_plugin_ctx* ctx, uint32_t id, int32_t source,
                         float weight)
{
    ages_mat_blend_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MAT_BLEND_DESC_VERSION;
    d.mask_source = source;
    d.channel = AGES_MAT_CHANNEL_R;
    d.weight = weight;
    return api->blend_set(ctx, id, &d);
}

static ages_result material(const ages_materials_api* api, ages_plugin_ctx* ctx, uint32_t id,
                            const ages_mat_entry* entries, uint32_t count)
{
    ages_mat_material_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_MAT_MATERIAL_DESC_VERSION;
    d.entry_count = count;
    d.entries = entries;
    return api->material_set(ctx, id, &d);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    const ages_materials_api* api = (const ages_materials_api*)target->api;
    ages_plugin_ctx* ctx = target->ctx;
    static const ages_mat_entry car[3] = {{LAYER_PAINT, 0, 0, 0},
                                          {LAYER_FLAKES, BLEND_FLAKES, AGES_MAT_OP_HORIZONTAL, 0},
                                          {LAYER_COAT, 0, AGES_MAT_OP_VERTICAL, 0}};
    static const ages_mat_entry rusted[2] = {{LAYER_PAINT, 0, 0, 0}, {LAYER_RUST, BLEND_RUST, AGES_MAT_OP_BLEND, 0}};
    ages_result r;
    (void)env;
    (void)state;
    r = layer(api, ctx, LAYER_PAINT, AGES_MAT_LAYER_METALLIC, AGES_MAT_ATTR_DIFFUSE_ALBEDO, 0.6f, 0.02f, 0.02f);
    if (r >= 0)
        r = layer(api, ctx, LAYER_FLAKES, AGES_MAT_LAYER_SECOND_LOBE, AGES_MAT_ATTR_F0, 0.9f, 0.85f, 0.8f);
    if (r >= 0)
        r = layer(api, ctx, LAYER_COAT, AGES_MAT_LAYER_SUBSURFACE, AGES_MAT_ATTR_MEAN_FREE_PATH, 10.0f, 10.0f, 10.0f);
    if (r >= 0) r = layer(api, ctx, LAYER_RUST, 0, AGES_MAT_ATTR_ROUGHNESS, 0.85f, 0.0f, 0.0f);
    if (r >= 0) r = blend(api, ctx, BLEND_FLAKES, AGES_MAT_MASK_CONSTANT, 0.25f);
    if (r >= 0) r = blend(api, ctx, BLEND_RUST, AGES_MAT_MASK_VERTEX_COLOR, 1.0f);
    if (r >= 0) r = material(api, ctx, MATERIAL_CAR, car, 3);
    if (r >= 0) r = material(api, ctx, MATERIAL_RUSTED, rusted, 2);
    return r;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    const ages_materials_api* api = (const ages_materials_api*)env->system.api;
    materials_state* s = (materials_state*)state;
    uint32_t i;
    for (i = 0; i < INSTANCES; ++i) {
        const ages_result r = api->instance_create(env->system.ctx, (i & 1u) ? MATERIAL_RUSTED : MATERIAL_CAR, 0,
                                                   &s->instances[i]);
        if (r < 0) return r;
    }
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    const ages_materials_api* api = (const ages_materials_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    materials_state* s = (materials_state*)state;
    const uint32_t first = (env->frame * SLICE) % INSTANCES;
    ages_mat_param params[SLICE];
    ages_mat_dirty dirty[64];
    ages_mat_f4 block[AGES_MAT_MAX_PARAM_F4];
    uint32_t i, count = 0, skipped = 0;
    ages_result r;

    memset(params, 0, sizeof params);
    for (i = 0; i < SLICE; ++i) {
        params[i].entry_path = 0x01u; /* the base layer */
        params[i].target = AGES_MAT_TARGET_ATTR;
        params[i].index = AGES_MAT_ATTR_ROUGHNESS;
        params[i].value.x = 0.1f + (float)((env->frame + i) % 80u) / 100.0f;
    }
    r = api->set_params_batch(ctx, s->instances + first, params, SLICE, &skipped);
    if (r < 0) return r;
    ages_cli_trace(env, &skipped, sizeof skipped);

    do {
        r = api->take_dirty(ctx, dirty, 64, &count);
        if (r < 0) return r;
    } while (count == 64);

    for (i = 0; i < SLICE; ++i) {
        uint32_t n = 0;
        r = api->instance_write_params(ctx, s->instances[first + i], block, AGES_MAT_MAX_PARAM_F4, &n);
        if (r < 0) return r;
        ages_cli_trace(env, block, (uint64_t)n * sizeof block[0]);
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_materials = {
    "materials", 0, sizeof(materials_state), assets, setup, frame, 0,
};
