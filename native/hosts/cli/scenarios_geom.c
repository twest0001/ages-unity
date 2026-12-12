/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* geom: builds, edits and queries meshes frame by frame, so that swaptest can
 * compare every result and the final state bit for bit. Operations a build does
 * not have yet (AGES_ERR_UNSUPPORTED) are skipped. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_geom.h"
#include "scenarios.h"

#define QUERIES 200
#define MAX_TRIANGLES 3000

typedef struct geom_state {
    ages_geom_mesh a, b, c, d;
    ages_geom_spatial spatial; /* on c */
} geom_state;

#define API(env) ((const ages_geom_api*)(env)->system.api)
#define CTX(env) ((env)->system.ctx)

#define TRY(call)                      \
    do {                               \
        const ages_result r_ = (call); \
        if (r_ < 0) return r_;         \
    } while (0)

/* A repeatable value in [0, 1) for (frame, i). */
static float noise(uint32_t frame, uint32_t i)
{
    uint32_t x = frame * 0x9E3779B1u ^ (i + 1) * 0x85EBCA77u;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    x *= 0x297A2D39u;
    x ^= x >> 15;
    return (float)(x >> 8) / 16777216.0f;
}

static ages_vec3 vec3(float x, float y, float z)
{
    ages_vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

static ages_result primitive(ages_cli_env* env, ages_geom_mesh mesh, uint32_t n)
{
    ages_geom_primitive_desc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.version = AGES_GEOM_PRIMITIVE_DESC_VERSION;
    d.kind = AGES_GEOM_PRIM_BOX + (int32_t)(n % 7u);
    d.flags = (n & 1u) ? AGES_GEOM_PRIM_FACE_GROUPS : 0u;
    d.extents = vec3(0.7f + noise(n, 0), 0.7f + noise(n, 1), 0.7f + noise(n, 2));
    d.steps[0] = d.kind == AGES_GEOM_PRIM_BOX ? 1u + n % 4u : 6u + n % 9u;
    d.steps[1] = d.kind == AGES_GEOM_PRIM_BOX ? 1u + n % 3u : (d.kind == AGES_GEOM_PRIM_DISC ? 2u : 8u + n % 7u);
    d.steps[2] = 2u;
    if (d.kind == AGES_GEOM_PRIM_BOX_SPHERE) d.steps[0] = 3u + n % 5u;
    d.material_id = (int32_t)(n % 3u);
    return API(env)->mesh_set_primitive(CTX(env), mesh, &d);
}

static ages_result info_of(ages_cli_env* env, ages_geom_mesh mesh, ages_geom_mesh_info* info)
{
    memset(info, 0, sizeof *info);
    info->size = sizeof *info;
    info->version = AGES_GEOM_MESH_INFO_VERSION;
    TRY(API(env)->mesh_info(CTX(env), mesh, info));
    ages_cli_trace(env, info, sizeof *info);
    return AGES_OK;
}

static ages_view view(void* data, uint64_t count, uint32_t stride)
{
    ages_view v;
    memset(&v, 0, sizeof v);
    v.data = data;
    v.count = count;
    v.stride = stride;
    return v;
}

/* Exports every layer the mesh has and folds the arrays into the trace. */
static ages_result trace_export(ages_cli_env* env, ages_geom_mesh mesh)
{
    ages_geom_mesh_info info;
    ages_geom_export_desc desc;
    ages_geom_export_counts counts;
    ages_geom_mesh_out out;
    TRY(info_of(env, mesh, &info));
    memset(&desc, 0, sizeof desc);
    desc.size = sizeof desc;
    desc.version = AGES_GEOM_EXPORT_DESC_VERSION;
    desc.flags = AGES_GEOM_EXPORT_BY_MATERIAL | AGES_GEOM_EXPORT_SOURCE_IDS;
    if (info.attributes & AGES_GEOM_ATTR_NORMALS) desc.flags |= AGES_GEOM_EXPORT_NORMALS;
    desc.uv_layer_count = info.uv_layer_count ? 1u : 0u;
    memset(&counts, 0, sizeof counts);
    counts.size = sizeof counts;
    counts.version = AGES_GEOM_EXPORT_COUNTS_VERSION;
    TRY(API(env)->mesh_export_counts(CTX(env), mesh, &desc, &counts));

    const uint64_t v = counts.vertex_count, t = counts.index_count / 3;
    const uint64_t bytes = v * (3 + 3 + 2 + 1) * 4 + counts.index_count * 4 + t * 4 +
                           counts.submesh_count * sizeof(ages_geom_submesh) + 4;
    uint8_t* block = (uint8_t*)calloc(1, (size_t)bytes);
    if (!block) return AGES_ERR_OUT_OF_MEMORY;
    uint8_t* at = block;
    memset(&out, 0, sizeof out);
    out.size = sizeof out;
    out.version = AGES_GEOM_MESH_OUT_VERSION;
    out.positions = view(at, v, 12);
    at += v * 12;
    out.normals = view(at, v, 12);
    at += v * 12;
    out.uvs[0] = view(at, v, 8);
    at += v * 8;
    out.source_vertex = view(at, v, 4);
    at += v * 4;
    out.indices = view(at, counts.index_count, 4);
    at += counts.index_count * 4;
    out.source_triangle = view(at, t, 4);
    at += t * 4;
    out.submeshes = view(at, counts.submesh_count, (uint32_t)sizeof(ages_geom_submesh));
    const ages_result r = API(env)->mesh_export(CTX(env), mesh, &desc, &out);
    if (r >= 0) ages_cli_trace(env, block, bytes);
    free(block);
    return r;
}

/* The result of an operation is part of the trace; only a misuse fails the run. */
static ages_result op_result(ages_cli_env* env, ages_result r)
{
    if (r == AGES_ERR_UNSUPPORTED) return AGES_OK;
    ages_cli_trace(env, &r, sizeof r);
    return r >= 0 || r == AGES_GEOM_ERR_FAILED || r == AGES_GEOM_ERR_TOO_LARGE ? AGES_OK : r;
}

static ages_result operations(ages_cli_env* env, geom_state* s)
{
    ages_geom_mesh_info info;

    ages_geom_normals_opts normals;
    memset(&normals, 0, sizeof normals);
    normals.size = sizeof normals;
    normals.version = AGES_GEOM_NORMALS_OPTS_VERSION;
    normals.mesh = s->a;
    normals.topology = AGES_GEOM_NORMALS_PER_VERTEX;
    TRY(op_result(env, API(env)->op_normals(CTX(env), &normals, 0)));

    ages_geom_boolean_opts boolean;
    memset(&boolean, 0, sizeof boolean);
    boolean.size = sizeof boolean;
    boolean.version = AGES_GEOM_BOOLEAN_OPTS_VERSION;
    boolean.a = s->a;
    boolean.b = s->b;
    boolean.out = s->d;
    boolean.operation = (int32_t)(env->frame / 8u % 3u);
    TRY(op_result(env, API(env)->op_boolean(CTX(env), &boolean, 0)));

    ages_geom_plane_cut_opts cut;
    memset(&cut, 0, sizeof cut);
    cut.size = sizeof cut;
    cut.version = AGES_GEOM_PLANE_CUT_OPTS_VERSION;
    cut.mesh = s->d;
    cut.plane_normal = vec3(0.6f, 0.0f, 0.8f);
    cut.cap_material_id = -1;
    cut.cap_group = -1;
    TRY(info_of(env, s->d, &info));
    if (info.triangle_count > 0) TRY(op_result(env, API(env)->op_plane_cut(CTX(env), &cut, 0)));

    ages_geom_simplify_opts simplify;
    memset(&simplify, 0, sizeof simplify);
    simplify.size = sizeof simplify;
    simplify.version = AGES_GEOM_SIMPLIFY_OPTS_VERSION;
    simplify.mesh = s->d;
    TRY(info_of(env, s->d, &info));
    simplify.target = AGES_GEOM_SIMPLIFY_TRIANGLES;
    simplify.target_count = info.triangle_count / 2;
    if (info.triangle_count > 16) TRY(op_result(env, API(env)->op_simplify(CTX(env), &simplify, 0)));
    return trace_export(env, s->d);
}

static ages_result run_batch(ages_cli_env* env, ages_geom_spatial spatial, int32_t kind, const void* in,
                             uint32_t in_stride, void* out, uint32_t out_stride)
{
    ages_geom_query_batch batch;
    memset(&batch, 0, sizeof batch);
    batch.size = sizeof batch;
    batch.version = AGES_GEOM_QUERY_BATCH_VERSION;
    batch.kind = kind;
    batch.spatial = spatial;
    batch.input.data = in;
    batch.input.count = QUERIES;
    batch.input.stride = in_stride;
    batch.output = view(out, QUERIES, out_stride);
    memset(out, 0, (size_t)out_stride * QUERIES);
    TRY(API(env)->query_range(CTX(env), &batch, 0, QUERIES, 0));
    ages_cli_trace(env, out, (uint64_t)out_stride * QUERIES);
    return AGES_OK;
}

static ages_result queries(ages_cli_env* env, const geom_state* s)
{
    ages_geom_ray rays[QUERIES];
    ages_geom_point_query points[QUERIES];
    ages_vec3 places[QUERIES];
    ages_geom_ray_hit hits[QUERIES];
    ages_geom_closest closest[QUERIES];
    float winding[QUERIES];
    memset(rays, 0, sizeof rays);
    for (uint32_t i = 0; i < QUERIES; ++i) {
        const float x = 4 * noise(env->frame, 4 * i) - 2, y = 4 * noise(env->frame, 4 * i + 1) - 2,
                    z = 4 * noise(env->frame, 4 * i + 2) - 2;
        const float len = sqrtf(x * x + y * y + z * z) + 1e-6f;
        rays[i].origin = vec3(2 * x, 2 * y, 2 * z);
        rays[i].direction = vec3(-x / len, -y / len, -z / len);
        rays[i].max_distance = i % 4u ? 0.0f : 3.0f;
        points[i].point = vec3(x, y, z);
        points[i].max_distance = i % 4u ? 0.0f : 0.5f;
        places[i] = vec3(x, y, z);
    }
    TRY(run_batch(env, s->spatial, AGES_GEOM_QUERY_RAY_NEAREST, rays, sizeof rays[0], hits, sizeof hits[0]));
    TRY(run_batch(env, s->spatial, AGES_GEOM_QUERY_CLOSEST_POINT, points, sizeof points[0], closest,
                  sizeof closest[0]));
    return run_batch(env, s->spatial, AGES_GEOM_QUERY_WINDING, places, sizeof places[0], winding, sizeof winding[0]);
}

static ages_result setup(ages_cli_env* env, void* state)
{
    geom_state* s = (geom_state*)state;
    ages_geom_config config;
    memset(&config, 0, sizeof config);
    config.size = sizeof config;
    config.version = AGES_GEOM_CONFIG_VERSION;
    config.uv_origin = AGES_GEOM_UV_ORIGIN_TOP_LEFT;
    TRY(API(env)->config_set(CTX(env), &config));
    TRY(API(env)->mesh_create(CTX(env), 1, &s->a));
    TRY(API(env)->mesh_create(CTX(env), 2, &s->b));
    TRY(API(env)->mesh_create(CTX(env), 3, &s->c));
    TRY(API(env)->mesh_create(CTX(env), 4, &s->d));
    TRY(API(env)->spatial_create(CTX(env), s->c, AGES_GEOM_SPATIAL_WINDING, &s->spatial));
    TRY(primitive(env, s->a, 1));
    TRY(primitive(env, s->b, 2));
    return API(env)->mesh_copy(CTX(env), s->a, s->c);
}

static ages_result frame(ages_cli_env* env, void* state)
{
    geom_state* s = (geom_state*)state;
    const uint32_t cycle = env->frame / 8u;
    ages_geom_mesh_info info;
    switch (env->frame % 8u) {
    case 0:
        TRY(primitive(env, s->a, cycle));
        return info_of(env, s->a, &info);
    case 1: {
        ages_transform t;
        memset(&t, 0, sizeof t);
        const float x = noise(cycle, 10) - 0.5f, y = noise(cycle, 11) - 0.5f, z = noise(cycle, 12) - 0.5f, w = 1;
        const float len = sqrtf(x * x + y * y + z * z + w * w);
        t.rot.x = x / len;
        t.rot.y = y / len;
        t.rot.z = z / len;
        t.rot.w = w / len;
        t.pos = vec3(noise(cycle, 13) - 0.5f, noise(cycle, 14) - 0.5f, noise(cycle, 15) - 0.5f);
        const float k = 0.8f + 0.4f * noise(cycle, 16);
        t.scale = vec3(cycle % 5u ? k : -k, k, k); /* sometimes mirrored */
        TRY(API(env)->mesh_copy(CTX(env), s->a, s->b));
        TRY(API(env)->mesh_transform(CTX(env), s->b, &t));
        return info_of(env, s->b, &info);
    }
    case 2:
        TRY(info_of(env, s->c, &info));
        if (info.triangle_count > MAX_TRIANGLES) TRY(API(env)->mesh_copy(CTX(env), s->a, s->c));
        else TRY(API(env)->mesh_append(CTX(env), s->c, s->b, 0));
        return info_of(env, s->c, &info);
    case 3: return cycle % 2u ? operations(env, s) : AGES_OK;
    case 4: {
        ages_geom_mesh_check check;
        memset(&check, 0, sizeof check);
        check.size = sizeof check;
        check.version = AGES_GEOM_MESH_CHECK_VERSION;
        TRY(API(env)->mesh_compact(CTX(env), s->c));
        TRY(API(env)->mesh_fill_triangles(CTX(env), s->b, AGES_GEOM_KEY_MATERIAL, (int32_t)(cycle % 5u)));
        TRY(API(env)->mesh_check(CTX(env), s->c, cycle % 16u ? 0u : AGES_GEOM_CHECK_SELF_INTERSECTIONS, &check));
        ages_cli_trace(env, &check, sizeof check);
        return info_of(env, s->c, &info);
    }
    case 5: return API(env)->spatial_build(CTX(env), s->spatial, 0);
    case 6: return queries(env, s);
    default:
        TRY(trace_export(env, s->c));
        /* Destroy and recreate, so the handle pool has a history. */
        if (cycle % 8u == 7u) {
            TRY(API(env)->mesh_destroy(CTX(env), s->b));
            TRY(API(env)->mesh_create(CTX(env), 100u + cycle, &s->b));
            TRY(primitive(env, s->b, cycle + 3u));
        }
        return AGES_OK;
    }
}

const ages_cli_scenario ages_cli_scenario_geom = {
    "geom", 0, sizeof(geom_state), 0, setup, frame, 0,
};
