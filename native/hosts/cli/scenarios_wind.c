/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Wind as a host drives it: 500 trees of three species baked through the public
 * API, a turning gust, a point source, a force with pulses, a moving capsule and
 * a velocity volume. The trace holds every bone record and the frame counts.
 *
 * The velocity grid is not part of saved state, so it is sent again every frame,
 * which is also what makes a hot swap invisible to the trace. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_wind.h"
#include "scenarios.h"

#define WIND_SPECIES 3u
#define WIND_INSTANCES 500u
#define WIND_BONES 7u
#define WIND_MAX_VERTS (WIND_BONES * 8u)
#define WIND_MAX_INDICES (WIND_BONES * 36u)
#define WIND_MAX_RECORDS 16384u
#define WIND_BLOB 16384u
#define WIND_GRID 4u

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct wind_host {
    ages_wind_world world;
    ages_wind_species species[WIND_SPECIES];
    ages_wind_instance instances[WIND_INSTANCES];
    ages_wind_source source;
    ages_wind_force force;
    ages_wind_capsule capsule;
    ages_wind_volume volume;
    ages_wind_bone_xform bones[WIND_MAX_RECORDS];
    uint8_t blob[WIND_BLOB];
    uint32_t blob_size;
} wind_host;

/* Scene (forward, right, up) in metres -> host axes. */
static ages_vec3 scene_dir(const ages_space* s, double forward, double right, double up)
{
    ages_vec3 v;
    v.x = (float)(forward * s->forward.x + right * s->right.x + up * s->up.x);
    v.y = (float)(forward * s->forward.y + right * s->right.y + up * s->up.y);
    v.z = (float)(forward * s->forward.z + right * s->right.z + up * s->up.z);
    return v;
}

static ages_vec3 scene_point(const ages_space* s, double forward, double right, double up)
{
    const double k = 1.0 / (double)s->meters_per_unit;
    return scene_dir(s, forward * k, right * k, up * k);
}

static ages_transform placed(const ages_space* s, double forward, double right)
{
    ages_transform t;
    memset(&t, 0, sizeof(t));
    t.rot.w = 1.0f;
    t.pos = scene_point(s, forward, right, 0.0);
    t.scale.x = t.scale.y = t.scale.z = 1.0f;
    return t;
}

/* A four-bone trunk with three horizontal branches; a closed box per bone. */
static const int32_t TREE_PARENT[WIND_BONES] = {-1, 0, 1, 2, 1, 2, 3};
static const double TREE_POS[WIND_BONES][3] = {{0, 0, 0}, {0, 0, 1}, {0, 0, 2}, {0, 0, 3},
                                               {0, 1, 1.4}, {0, -1, 2.4}, {0.8, 0, 3.3}};

static ages_result AGES_CALL blob_write(void* user, const void* data, uint64_t size)
{
    wind_host* h = (wind_host*)user;
    if (size > WIND_BLOB - h->blob_size) return AGES_ERR_BUFFER_TOO_SMALL;
    memcpy(h->blob + h->blob_size, data, (size_t)size);
    h->blob_size += (uint32_t)size;
    return AGES_OK;
}

static ages_result bake_tree(ages_cli_env* env, wind_host* h, const ages_loader_binding* target, uint32_t which)
{
    const ages_wind_api* api = (const ages_wind_api*)target->api;
    const ages_space* space = env->space;
    ages_vec3 positions[WIND_MAX_VERTS];
    uint32_t indices[WIND_MAX_INDICES];
    uint16_t vertex_bone[WIND_MAX_VERTS];
    uint32_t group[WIND_BONES];
    ages_transform bind[WIND_BONES];
    static const uint32_t box[36] = {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2,
                                     1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3};
    const double height = 1.0 + 0.4 * (double)which;
    uint32_t vertex_count = 0, index_count = 0;

    for (uint32_t b = 0; b < WIND_BONES; ++b) {
        const double* p = TREE_POS[b];
        const int32_t parent = TREE_PARENT[b];
        bind[b] = placed(space, 0, 0);
        bind[b].pos = scene_point(space, p[0] * height, p[1] * height, p[2] * height);
        group[b] = b < 4u ? 0u : 1u;
        /* The box runs from the bone towards its parent; the root's is a stub. */
        const double qf = parent < 0 ? p[0] : TREE_POS[parent][0];
        const double qr = parent < 0 ? p[1] : TREE_POS[parent][1];
        const double qu = parent < 0 ? p[2] + 0.2 : TREE_POS[parent][2];
        const int vertical = fabs(qu - p[2]) > fabs(qr - p[1]) && fabs(qu - p[2]) > fabs(qf - p[0]);
        const double r = b < 4u ? 0.12 : 0.05;
        for (uint32_t v = 0; v < 8u; ++v) {
            const double a = (v & 1u) ? r : -r, c = (v & 2u) ? r : -r;
            const int end = (v & 4u) != 0;
            double f = (end ? qf : p[0]) * height, rr = (end ? qr : p[1]) * height, u = (end ? qu : p[2]) * height;
            if (vertical) {
                f += a;
                rr += c;
            } else {
                u += c;
                f += a * 0.7;
                rr += a * 0.7;
            }
            positions[vertex_count + v] = scene_point(space, f, rr, u);
            vertex_bone[vertex_count + v] = (uint16_t)b;
        }
        for (uint32_t i = 0; i < 36u; ++i) indices[index_count + i] = vertex_count + box[i];
        vertex_count += 8u;
        index_count += 36u;
    }

    ages_wind_bake_input in;
    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->default_bake_input(target->ctx, &in));
    in.positions = positions;
    in.indices = indices;
    in.vertex_bone = vertex_bone;
    in.bone_parent = TREE_PARENT;
    in.bone_bind = bind;
    in.bone_group = group;
    in.vertex_count = vertex_count;
    in.index_count = index_count;
    in.bone_count = WIND_BONES;
    in.group_count = 2;

    ages_writer writer;
    writer.user = h;
    writer.write = blob_write;
    h->blob_size = 0;
    TRY(api->bake_skeleton(target->ctx, &in, &writer));
    return api->asset_register(target->ctx, 100u + which, h->blob, h->blob_size);
}

static ages_result assets(ages_cli_env* env, void* state, const ages_loader_binding* target)
{
    for (uint32_t i = 0; i < WIND_SPECIES; ++i) TRY(bake_tree(env, (wind_host*)state, target, i));
    return AGES_OK;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    wind_host* h = (wind_host*)state;
    const ages_wind_api* api = (const ages_wind_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_space* space = env->space;

    ages_wind_world_desc wd;
    memset(&wd, 0, sizeof(wd));
    wd.size = sizeof(wd);
    wd.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->world_create(ctx, &wd, &h->world));

    for (uint32_t i = 0; i < WIND_SPECIES; ++i) {
        ages_wind_species_desc sd;
        memset(&sd, 0, sizeof(sd));
        sd.size = sizeof(sd);
        sd.version = AGES_WIND_STRUCT_VERSION;
        sd.asset_id = 100u + i;
        sd.max_active_tracks = 64;
        TRY(api->species_create(ctx, h->world, &sd, &h->species[i]));
    }
    for (uint32_t i = 0; i < WIND_INSTANCES; ++i) {
        const ages_transform t = placed(space, 3.0 * (double)(i % 25u), 3.0 * (double)(i / 25u));
        TRY(api->instances_create(ctx, h->world, h->species[i % WIND_SPECIES], &t, 1, &h->instances[i]));
    }

    ages_wind_source_desc source;
    memset(&source, 0, sizeof(source));
    source.size = sizeof(source);
    source.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->default_source(ctx, AGES_WIND_SOURCE_POINT, &source));
    source.position = scene_point(space, 12.0, 12.0, 2.0);
    TRY(api->source_create(ctx, h->world, &source, &h->source));

    ages_wind_force_desc force;
    memset(&force, 0, sizeof(force));
    force.size = sizeof(force);
    force.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->default_force(ctx, AGES_WIND_FORCE_RADIAL, &force));
    force.origin = scene_point(space, 45.0, 30.0, 1.0);
    TRY(api->force_create(ctx, h->world, &force, &h->force));

    ages_wind_capsule_desc capsule;
    memset(&capsule, 0, sizeof(capsule));
    capsule.size = sizeof(capsule);
    capsule.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->default_capsule(ctx, &capsule));
    capsule.a = scene_point(space, 0, 0, 0);
    capsule.b = scene_point(space, 0, 0, 2.0);
    TRY(api->capsule_create(ctx, h->world, &capsule, &h->capsule));

    ages_wind_volume_desc volume;
    memset(&volume, 0, sizeof(volume));
    volume.size = sizeof(volume);
    volume.version = AGES_WIND_STRUCT_VERSION;
    volume.uvw_to_world = placed(space, 50.0, 0);
    volume.uvw_to_world.scale.x = volume.uvw_to_world.scale.y = volume.uvw_to_world.scale.z =
        (float)(12.0 / (double)space->meters_per_unit);
    volume.dim_x = volume.dim_y = volume.dim_z = WIND_GRID;
    volume.velocity_to_mps = 1.0f;
    volume.enabled = 1;
    TRY(api->volume_create(ctx, h->world, &volume, &h->volume));
    return AGES_OK;
}

static ages_result edit(ages_cli_env* env, wind_host* h)
{
    const ages_wind_api* api = (const ages_wind_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const ages_space* space = env->space;
    const double f = (double)env->frame;

    ages_wind_params wind;
    memset(&wind, 0, sizeof(wind));
    wind.size = sizeof(wind);
    wind.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->get_wind(ctx, h->world, &wind));
    wind.speed_mps = (float)(6.0 + 5.0 * sin(0.02 * f));
    wind.direction = scene_dir(space, cos(0.003 * f), sin(0.003 * f), 0.0);
    TRY(api->set_wind(ctx, h->world, &wind));

    ages_wind_capsule_desc capsule;
    memset(&capsule, 0, sizeof(capsule));
    capsule.size = sizeof(capsule);
    capsule.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->default_capsule(ctx, &capsule));
    capsule.a = scene_point(space, 0.1 * f, 6.0, 0.0);
    capsule.b = scene_point(space, 0.1 * f, 6.0, 2.0);
    TRY(api->capsule_update(ctx, h->world, h->capsule, &capsule));

    if (env->frame % 90u == 30u) {
        ages_wind_event_desc event;
        memset(&event, 0, sizeof(event));
        event.size = sizeof(event);
        event.version = AGES_WIND_STRUCT_VERSION;
        TRY(api->default_event(ctx, (env->frame / 90u) % 3u, &event));
        TRY(api->force_emit_event(ctx, h->world, h->force, &event));
    }

    ages_wind_volume_desc volume;
    memset(&volume, 0, sizeof(volume));
    volume.size = sizeof(volume);
    volume.version = AGES_WIND_STRUCT_VERSION;
    volume.uvw_to_world = placed(space, 50.0, 0);
    volume.uvw_to_world.scale.x = volume.uvw_to_world.scale.y = volume.uvw_to_world.scale.z =
        (float)(12.0 / (double)space->meters_per_unit);
    volume.dim_x = volume.dim_y = volume.dim_z = WIND_GRID;
    volume.velocity_to_mps = 1.0f;
    volume.enabled = 1;
    ages_vec3 grid[WIND_GRID * WIND_GRID * WIND_GRID];
    for (uint32_t i = 0; i < WIND_GRID * WIND_GRID * WIND_GRID; ++i)
        grid[i] = scene_dir(space, 4.0 * sin(0.05 * f + (double)i), 2.0, 0.0);
    return api->volume_set(ctx, h->world, h->volume, &volume, grid, WIND_GRID * WIND_GRID * WIND_GRID);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    wind_host* h = (wind_host*)state;
    const ages_wind_api* api = (const ages_wind_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    TRY(edit(env, h));

    ages_wind_update_info info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_WIND_STRUCT_VERSION;
    TRY(api->update_begin(ctx, h->world, 1.0f / 60.0f, &info));
    if (info.bone_count > WIND_MAX_RECORDS) return AGES_ERR_BUFFER_TOO_SMALL;

    memset(h->bones, 0, (size_t)info.bone_count * sizeof(h->bones[0]));
    ages_view view;
    view.data = h->bones;
    view.count = info.bone_count;
    view.stride = (uint32_t)sizeof(h->bones[0]);
    view._pad0 = 0;
    /* Shared tracks first, then the rest in a number of slices that varies. */
    TRY(api->simulate(ctx, h->world, 0, info.cardinal_count, &view));
    const uint32_t rest = info.track_count - info.cardinal_count;
    const uint32_t slices = 2u + env->frame % 2u;
    for (uint32_t s = 0; s < slices; ++s) {
        const uint32_t a = rest * s / slices, b = rest * (s + 1u) / slices;
        TRY(api->simulate(ctx, h->world, info.cardinal_count + a, b - a, &view));
    }
    TRY(api->update_end(ctx, h->world));

    ages_cli_trace(env, &info.cardinal_count, sizeof(info.cardinal_count));
    ages_cli_trace(env, &info.track_count, sizeof(info.track_count));
    ages_cli_trace(env, &info.promoted_count, sizeof(info.promoted_count));
    ages_cli_trace(env, &info.fading_count, sizeof(info.fading_count));
    ages_cli_trace(env, h->bones, (uint64_t)info.bone_count * sizeof(h->bones[0]));
    if (env->frame % 120u == 119u)
        printf("  wind frame %u: %u tracks, %u promoted, %u fading, %u dropped\n", env->frame, info.track_count,
               info.promoted_count, info.fading_count, info.dropped_promotions);
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_wind = {"wind", NULL, sizeof(wind_host), assets, setup, frame, NULL};
