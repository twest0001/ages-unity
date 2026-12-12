/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Distance fields: two baked boxes, moving instances, distance and ray queries.
 * The host owns the mesh blobs and registers them into every new image. */
#include <stdlib.h>
#include <string.h>

#include "ages/ages_sdf.h"
#include "scenarios.h"

#define API(env) ((const ages_sdf_api*)(env)->system.api)
#define CTX(env) ((env)->system.ctx)
#define MESHES 2
#define INSTANCES 12
#define TRY(x)                      \
    do {                            \
        const ages_result r_ = (x); \
        if (r_ < 0) return r_;      \
    } while (0)

typedef struct sdf_state {
    uint8_t* blob[MESHES];
    uint64_t size[MESHES];
    ages_sdf_scene scene;
    ages_sdf_view view;
    ages_sdf_instance instances[INSTANCES];
} sdf_state;

static const ages_sdf_mesh kMesh[MESHES] = {{11}, {12}};

static ages_result bake_box(const ages_sdf_api* api, ages_plugin_ctx* ctx, float x, float y, float z, uint8_t** blob,
                            uint64_t* size)
{
    float positions[8][3];
    for (int i = 0; i < 8; ++i) {
        positions[i][0] = (i & 1) ? x : -x;
        positions[i][1] = (i & 2) ? y : -y;
        positions[i][2] = (i & 4) ? z : -z;
    }
    /* Outward with cross(b - a, c - a), the library's default. */
    static const uint32_t indices[36] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                                         2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    ages_sdf_mesh_input input;
    memset(&input, 0, sizeof input);
    input.size = sizeof input;
    input.version = AGES_SDF_MESH_INPUT_VERSION;
    input.positions = (ages_cview){positions, 8, sizeof positions[0], 0};
    input.indices = (ages_cview){indices, 36, sizeof indices[0], 0};

    ages_sdf_bake_settings settings;
    memset(&settings, 0, sizeof settings);
    settings.size = sizeof settings;
    settings.version = AGES_SDF_BAKE_SETTINGS_VERSION;
    TRY(api->default_bake_settings(ctx, &settings));
    ages_sdf_bake bake;
    TRY(api->bake_begin(ctx, &input, &settings, &bake));
    ages_sdf_bake_info info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    info.version = AGES_SDF_BAKE_INFO_VERSION;
    ages_result r = api->bake_info(ctx, bake, &info);
    if (r >= 0) r = api->bake_run(ctx, bake, 0, info.total_cells);
    if (r >= 0) r = api->bake_finish(ctx, bake, size);
    if (r >= 0) {
        *blob = (uint8_t*)malloc((size_t)*size);
        const ages_view out = {*blob, *size, 1, 0};
        r = *blob ? api->bake_read(ctx, bake, &out) : AGES_ERR_OUT_OF_MEMORY;
    }
    api->bake_destroy(ctx, bake);
    return r;
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    (void)env;
    sdf_state* s = (sdf_state*)state;
    const ages_sdf_api* api = (const ages_sdf_api*)target->api;
    if (!s->blob[0]) {
        TRY(bake_box(api, target->ctx, 0.5f, 0.5f, 0.5f, &s->blob[0], &s->size[0]));
        TRY(bake_box(api, target->ctx, 0.8f, 0.3f, 0.4f, &s->blob[1], &s->size[1]));
    }
    for (int i = 0; i < MESHES; ++i) {
        const ages_cview view = {s->blob[i], s->size[i], 1, 0};
        TRY(api->mesh_register(target->ctx, kMesh[i], &view));
    }
    return AGES_OK;
}

static ages_sdf_instance_desc place(int i, uint32_t frame)
{
    ages_sdf_instance_desc d;
    memset(&d, 0, sizeof d);
    /* Every other instance circles in 64 steps, as exact fractions. */
    const uint32_t step = (i & 1) ? (frame + (uint32_t)i * 5u) % 64u : 0u;
    const float along = (float)(step < 32u ? step : 64u - step) / 16.0f;
    d.transform.rot.w = 1.0f;
    d.transform.pos.x = (float)(i % 4) * 3.0f + along;
    d.transform.pos.y = (float)(i / 4) * 3.0f;
    d.transform.scale.x = d.transform.scale.y = d.transform.scale.z = 1.0f;
    d.mesh = kMesh[i % MESHES];
    return d;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    sdf_state* s = (sdf_state*)state;
    const ages_sdf_api* api = API(env);
    ages_sdf_scene_desc desc;
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = AGES_SDF_SCENE_DESC_VERSION;
    TRY(api->scene_create(CTX(env), &desc, &s->scene));
    ages_sdf_view_desc view;
    memset(&view, 0, sizeof view);
    view.size = sizeof view;
    view.version = AGES_SDF_VIEW_DESC_VERSION;
    TRY(api->default_view_desc(CTX(env), &view));
    TRY(api->view_create(CTX(env), s->scene, &view, &s->view));
    ages_sdf_instance_desc descs[INSTANCES];
    for (int i = 0; i < INSTANCES; ++i) descs[i] = place(i, 0);
    TRY(api->instances_create(CTX(env), s->scene, descs, INSTANCES, s->instances));
    return api->scene_commit(CTX(env), s->scene);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    sdf_state* s = (sdf_state*)state;
    const ages_sdf_api* api = API(env);
    ages_sdf_instance_desc descs[INSTANCES];
    for (int i = 0; i < INSTANCES; ++i) descs[i] = place(i, env->frame);
    TRY(api->instances_update(CTX(env), s->scene, s->instances, descs, INSTANCES));
    TRY(api->scene_commit(CTX(env), s->scene));

    ages_vec3 points[8];
    ages_sdf_ray rays[8];
    memset(rays, 0, sizeof rays);
    for (int i = 0; i < 8; ++i) {
        const float u = (float)((env->frame + (uint32_t)i * 17u) % 40u) / 4.0f;
        points[i] = (ages_vec3){u, (float)i, 0.25f};
        rays[i].origin[0] = -4.0f;
        rays[i].origin[1] = u * 0.75f;
        rays[i].direction[0] = 1.0f;
        rays[i].max_t = 30.0f;
    }
    ages_sdf_distance_result distances[8];
    ages_sdf_ray_hit hits[8];
    memset(distances, 0, sizeof distances);
    memset(hits, 0, sizeof hits);
    TRY(api->query_distance(CTX(env), s->scene, points, 8.0f, distances, 0, 8));
    TRY(api->query_rays(CTX(env), s->scene, rays, hits, 0, 8));
    ages_cli_trace(env, distances, sizeof distances);
    ages_cli_trace(env, hits, sizeof hits);
    return AGES_OK;
}

static void teardown(ages_cli_env* env, void* state)
{
    (void)env;
    sdf_state* s = (sdf_state*)state;
    for (int i = 0; i < MESHES; ++i) free(s->blob[i]);
}

const ages_cli_scenario ages_cli_scenario_sdf = {
    "sdf", 0, sizeof(sdf_state), assets, setup, frame, teardown,
};
