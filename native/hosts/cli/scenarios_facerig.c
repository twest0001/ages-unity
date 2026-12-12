/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Face rigs as a host drives them: 32 faces with changing GUI and raw controls,
 * LOD changes, and faces created and destroyed while the others keep running.
 * Every output is folded into the trace, so a hot swap must reproduce it. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_facerig.h"
#include "scenarios.h"

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

#define FACES 32
#define RIG_ID 0x46414345u
#define JOINTS 8
#define RAWS 6
#define GUIS 3
#define CORRECTIVES 2
#define SHAPES 4
#define MAPS 2
#define LODS 3
#define ROWS (JOINTS * 6)

typedef struct facerig_host {
    ages_facerig_instance face[FACES];
    ages_transform joints[FACES * JOINTS];
    float shapes[FACES * SHAPES];
    float maps[FACES * MAPS];
} facerig_host;

typedef struct blob {
    unsigned char* data;
    uint64_t size;
} blob;

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    blob* b = (blob*)user;
    unsigned char* grown = (unsigned char*)realloc(b->data, (size_t)(b->size + size));
    if (!grown) return AGES_ERR_OUT_OF_MEMORY;
    memcpy(grown + b->size, data, (size_t)size);
    b->data = grown;
    b->size += size;
    return AGES_OK;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    static const char* gui_names[GUIS] = {"gui_a", "gui_b", "gui_c"};
    static const char* raw_names[RAWS] = {"raw_0", "raw_1", "raw_2", "raw_3", "raw_4", "raw_5"};
    static const char* joint_names[JOINTS] = {"root", "j1", "j2", "j3", "j4", "j5", "j6", "j7"};
    static const char* shape_names[SHAPES] = {"s0", "s1", "s2", "s3"};
    static const char* map_names[MAPS] = {"m0", "m1"};
    static const ages_facerig_map_row gui_rows[] = {{0, 0, 0.0f, 1.0f, 1.0f, 0.0f},  {0, 1, -1.0f, 0.0f, -1.0f, 0.0f},
                                                    {1, 2, 0.0f, 1.0f, 1.0f, 0.0f},  {1, 3, -1.0f, 0.0f, -1.0f, 0.0f},
                                                    {2, 4, 0.0f, 0.5f, 2.0f, 0.0f},  {2, 5, 0.5f, 1.0f, 2.0f, -1.0f}};
    static const ages_facerig_corrective_term terms[] = {{0, 0, 1.0f}, {0, 2, 1.5f}, {1, 1, 1.0f}, {1, 3, 1.0f}, {1, 4, 0.5f}};
    static const ages_facerig_blend_binding blends[SHAPES] = {{0, 0}, {2, 1}, {6, 2}, {7, 3}};
    static const uint32_t blend_lods[LODS] = {4, 2, 0};
    static const ages_facerig_map_row map_rows[] = {{4, 0, 0.0f, 1.0f, 0.75f, 0.0f}, {6, 1, 0.0f, 1.0f, 1.0f, 0.0f}};
    static const uint32_t map_lods[LODS] = {2, 1, 0};
    static const uint16_t lod_rows[LODS] = {ROWS, ROWS / 2, 6};
    static const uint16_t inputs[RAWS + CORRECTIVES] = {0, 1, 2, 3, 4, 5, 6, 7};
    static uint16_t outputs[ROWS];
    static float values[ROWS * (RAWS + CORRECTIVES)];
    static int32_t parents[JOINTS];
    static ages_transform neutral[JOINTS];
    for (uint32_t r = 0; r < ROWS; ++r) outputs[r] = (uint16_t)((r / 6u) * 9u + r % 6u);
    for (uint32_t v = 0; v < ROWS * (RAWS + CORRECTIVES); ++v) values[v] = 0.001f * (float)((int)((v * 37u) % 101u) - 50);
    for (uint32_t j = 0; j < JOINTS; ++j) {
        parents[j] = (int32_t)j - 1;
        memset(&neutral[j], 0, sizeof(neutral[j]));
        neutral[j].pos.y = 0.1f * (float)j;
        neutral[j].rot.w = 1.0f;
        neutral[j].scale.x = neutral[j].scale.y = neutral[j].scale.z = 1.0f;
    }
    const ages_facerig_joint_group group = {ROWS, RAWS + CORRECTIVES, lod_rows, inputs, outputs, values};

    ages_facerig_rig_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_FACERIG_RIG_DESC_VERSION;
    d.lod_count = LODS;
    d.joint_count = JOINTS;
    d.gui_count = GUIS;
    d.raw_count = RAWS;
    d.corrective_count = CORRECTIVES;
    d.blend_shape_count = SHAPES;
    d.anim_map_count = MAPS;
    d.gui_row_count = 6;
    d.corrective_term_count = 5;
    d.joint_group_count = 1;
    d.blend_binding_count = SHAPES;
    d.map_row_count = MAPS;
    d.joint_parents = parents;
    d.joint_neutral = neutral;
    d.gui_names = gui_names;
    d.raw_names = raw_names;
    d.joint_names = joint_names;
    d.blend_shape_names = shape_names;
    d.anim_map_names = map_names;
    d.gui_rows = gui_rows;
    d.corrective_terms = terms;
    d.joint_groups = &group;
    d.blend_bindings = blends;
    d.lod_blend_binding_counts = blend_lods;
    d.map_rows = map_rows;
    d.lod_map_row_counts = map_lods;

    (void)env;
    (void)state;
    const ages_facerig_api* api = (const ages_facerig_api*)target->api;
    blob b = {NULL, 0};
    const ages_writer w = {&b, blob_write};
    ages_result res = api->rig_cook(target->ctx, &d, &w);
    if (res >= 0) res = api->asset_register(target->ctx, RIG_ID, b.data, b.size, 0);
    free(b.data);
    return res;
}

static ages_result create_face(ages_cli_env* env, facerig_host* h, uint32_t i)
{
    const ages_facerig_api* api = (const ages_facerig_api*)env->system.api;
    ages_facerig_instance_desc d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_FACERIG_INSTANCE_DESC_VERSION;
    d.rig = RIG_ID;
    d.lod = i % LODS;
    d.user_data = i;
    return api->instance_create(env->system.ctx, &d, &h->face[i]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    facerig_host* h = (facerig_host*)state;
    for (uint32_t i = 0; i < FACES; ++i) TRY(create_face(env, h, i));
    return AGES_OK;
}

static ages_result frame(ages_cli_env* env, void* state)
{
    facerig_host* h = (facerig_host*)state;
    const ages_facerig_api* api = (const ages_facerig_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t f = env->frame;

    if (f % 11u == 5u) {
        const uint32_t i = (f / 11u) % FACES;
        TRY(api->instance_destroy(ctx, h->face[i]));
        TRY(create_face(env, h, i));
    }
    if (f % 7u == 3u) TRY(api->instance_set_lod(ctx, h->face[f % FACES], (f / 7u) % LODS));

    uint32_t offsets[FACES], joint_at[FACES], shape_at[FACES], map_at[FACES];
    int32_t results[FACES];
    for (uint32_t i = 0; i < FACES; ++i) {
        offsets[i] = 0;
        joint_at[i] = i * JOINTS;
        shape_at[i] = i * SHAPES;
        map_at[i] = i * MAPS;
        /* A third of the faces keep their stored values. */
        if ((i + f / 13u) % 3u == 0) continue;
        const int32_t kind = (i % 2u) ? AGES_FACERIG_KIND_RAW_CONTROL : AGES_FACERIG_KIND_GUI_CONTROL;
        const uint16_t index = (uint16_t)((f + i) % GUIS);
        const float value = (float)sin(0.05 * (double)f + (double)i);
        TRY(api->instance_set_controls(ctx, h->face[i], kind, &index, &value, 1));
    }

    ages_facerig_frame fr;
    memset(&fr, 0, sizeof(fr));
    fr.size = sizeof(fr);
    fr.version = AGES_FACERIG_FRAME_VERSION;
    fr.instance_count = FACES;
    fr.flags = (f % 2u) ? AGES_FACERIG_FRAME_OUTPUT_COMPOSED : 0u;
    fr.instances = h->face;
    fr.control_offsets = offsets;
    fr.joints = h->joints;
    fr.joint_offsets = joint_at;
    fr.blend_weights = h->shapes;
    fr.blend_offsets = shape_at;
    fr.map_weights = h->maps;
    fr.map_offsets = map_at;
    fr.results = results;
    api->evaluate_range(ctx, &fr, 0, FACES, 0);
    for (uint32_t i = 0; i < FACES; ++i) TRY(results[i]);

    for (uint32_t i = 0; i < FACES * JOINTS; ++i) {
        ages_cli_trace(env, &h->joints[i].rot, sizeof(h->joints[i].rot));
        ages_cli_trace(env, &h->joints[i].pos, sizeof(h->joints[i].pos));
        ages_cli_trace(env, &h->joints[i].scale, sizeof(h->joints[i].scale));
    }
    ages_cli_trace(env, h->shapes, sizeof(h->shapes));
    ages_cli_trace(env, h->maps, sizeof(h->maps));
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_facerig = {
    "facerig", NULL, sizeof(facerig_host), assets, setup, frame, NULL,
};
