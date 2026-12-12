/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Runtime virtual textures as a host drives them: two textures sharing a pool,
 * a non-square one on its own pool (recreated small for part of the run, so that
 * it thrashes), a camera flight that writes synthetic feedback, and
 * invalidations. The host keeps its own copy of the page tables, as the GPU
 * would, and the trace folds in those tables rather than the raw writes: a hot
 * swap rewrites every table once, with the same contents.
 *
 * `ages_host_cli run vt --frames 600` prints the hash after frame 599. It must
 * equal VT_GOLDEN on linux x86_64. */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ages/ages_vt.h"
#include "scenarios.h"

#define VT_GOLDEN 0xd3c173f21363548bull /* linux x86_64 */
#define VT_GOLDEN_FRAME 599u
#define VT_TEXTURES 3u
#define VT_SIZE 64u              /* page-table width of mip 0 */
#define VT_TABLE_TEXELS 5461u    /* 64^2 + 32^2 + ... + 1 */
#define VT_PAGES 64u
#define VT_WRITES 32768u
#define VT_WORDS 512u

#define TRY(call)                    \
    do {                             \
        const ages_result r_ = call; \
        if (r_ < 0) return r_;       \
    } while (0)

typedef struct vt_texture_host {
    ages_vt_texture handle;
    ages_vt_volume volume;
    uint32_t table_id, max_level, width, height;
    uint32_t table[VT_TABLE_TEXELS];
} vt_texture_host;

typedef struct vt_host {
    ages_vt vt;
    ages_vt_pool pools[2];
    vt_texture_host textures[VT_TEXTURES];
    /* Per-frame scratch; its contents do not matter across a swap. */
    ages_vt_page pages[VT_PAGES];
    ages_vt_table_write writes[VT_WRITES];
    ages_vt_table_range ranges[AGES_VT_MAX_TEXTURES * AGES_VT_MAX_LEVELS];
    ages_vt_gpu_texture constants[AGES_VT_MAX_TEXTURES];
    uint32_t words[VT_WORDS];
} vt_host;

/* Scene (forward, right, up) -> host axes. */
static ages_vec3 scene_dir(const ages_space* s, double forward, double right, double up)
{
    ages_vec3 v;
    v.x = (float)(forward * s->forward.x + right * s->right.x + up * s->up.x);
    v.y = (float)(forward * s->forward.y + right * s->right.y + up * s->up.y);
    v.z = (float)(forward * s->forward.z + right * s->right.z + up * s->up.z);
    return v;
}

/* Scene metres -> host units. */
static void scene_point(const ages_space* s, double forward, double right, double up, double out[3])
{
    const double k = 1.0 / (double)s->meters_per_unit;
    out[0] = (forward * s->forward.x + right * s->right.x + up * s->up.x) * k;
    out[1] = (forward * s->forward.y + right * s->right.y + up * s->up.y) * k;
    out[2] = (forward * s->forward.z + right * s->right.z + up * s->up.z) * k;
}

/* Where each texture lies, in scene metres: {forward, right, length, width}. */
static const double kPlaces[VT_TEXTURES][4] = {
    {0.0, -256.0, 512.0, 512.0},
    {512.0, -256.0, 512.0, 512.0},
    {0.0, 256.0, 1024.0, 256.0},
};

static ages_result make_texture(ages_cli_env* env, vt_host* h, uint32_t i, uint32_t pool_width)
{
    const ages_vt_api* api = (const ages_vt_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const double k = 1.0 / (double)env->space->meters_per_unit;
    vt_texture_host* t = &h->textures[i];
    const uint32_t pool = i < 2u ? 0u : 1u;

    memset(t, 0, sizeof(*t));
    scene_point(env->space, kPlaces[i][0], kPlaces[i][1], -50.0, t->volume.origin);
    t->volume.axis_u = scene_dir(env->space, 1.0, 0.0, 0.0);
    t->volume.axis_v = scene_dir(env->space, 0.0, 1.0, 0.0);
    t->volume.axis_up = scene_dir(env->space, 0.0, 0.0, 1.0);
    t->volume.size_u = (float)(kPlaces[i][2] * k);
    t->volume.size_v = (float)(kPlaces[i][3] * k);
    t->volume.size_up = (float)(100.0 * k);

    ages_vt_rvt_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.size = sizeof(settings);
    settings.version = AGES_VT_RVT_SETTINGS_VERSION;
    settings.material_type = i < 2u ? AGES_VT_MATERIAL_BASE_COLOR : AGES_VT_MATERIAL_BASE_COLOR_NORMAL_ROUGHNESS;
    settings.size_in_pages = VT_SIZE;
    settings.tile_size = 128;
    settings.tile_border = 4;
    settings.pool_width_in_pages = pool_width;

    ages_vt_pool_desc pool_desc;
    ages_vt_texture_desc desc;
    TRY(api->describe_rvt(ctx, &settings, &t->volume, &pool_desc, &desc));
    if (h->pools[pool].id == AGES_NULL_ID) TRY(api->pool_create(ctx, h->vt, &pool_desc, &h->pools[pool]));
    desc.pool = h->pools[pool];
    if (i == 1u) desc.flags |= AGES_VT_TEXTURE_CONTINUOUS_UPDATE;
    TRY(api->texture_create(ctx, h->vt, &desc, &t->handle));

    ages_vt_texture_info info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_VT_TEXTURE_INFO_VERSION;
    TRY(api->texture_info(ctx, h->vt, t->handle, &info));
    t->table_id = info.table_id;
    t->max_level = info.max_level;
    t->width = info.page_table_width;
    t->height = info.page_table_height;
    return t->width <= VT_SIZE && t->height <= VT_SIZE ? AGES_OK : AGES_ERR_STATE;
}

static ages_result setup(ages_cli_env* env, void* state)
{
    vt_host* h = (vt_host*)state;
    const ages_vt_api* api = (const ages_vt_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    TRY(api->create(ctx, &h->vt));

    ages_vt_quality q;
    memset(&q, 0, sizeof(q));
    q.size = sizeof(q);
    q.version = AGES_VT_QUALITY_VERSION;
    TRY(api->default_quality(ctx, &q));
    q.max_uploads_per_frame = 12; /* small enough to throttle */
    q.max_pages_produced_per_frame = 24;
    TRY(api->set_quality(ctx, h->vt, &q));

    for (uint32_t i = 0; i < VT_TEXTURES; ++i) TRY(make_texture(env, h, i, i < 2u ? 16u : 12u));
    return AGES_OK;
}

/* The camera's place in scene metres. */
static void camera(uint32_t frame, double* forward, double* right)
{
    *forward = 500.0 + 450.0 * sin(0.011 * (double)frame);
    *right = 180.0 * sin(0.017 * (double)frame) + ((frame / 200u) % 2u ? 220.0 : 0.0);
}

/* What the GPU would read back: one word per point of a grid ahead of the
 * camera, a coarser level further away, and a few words that name nothing. */
static uint32_t feedback(vt_host* h, uint32_t frame)
{
    double cf, cr;
    uint32_t n = 0;
    camera(frame, &cf, &cr);
    for (uint32_t row = 0; row < 20u; ++row) {
        for (uint32_t col = 0; col < 20u; ++col) {
            const double ahead = 2.0 + (double)(row * row);
            const double side = ((double)col - 9.5) * (1.0 + 0.6 * (double)row);
            for (uint32_t i = 0; i < VT_TEXTURES; ++i) {
                const vt_texture_host* t = &h->textures[i];
                const double u = (cf + ahead - kPlaces[i][0]) / kPlaces[i][2];
                const double v = (cr + side - kPlaces[i][1]) / kPlaces[i][3];
                if (u < 0.0 || u >= 1.0 || v < 0.0 || v >= 1.0 || n >= VT_WORDS) continue;
                uint32_t level = 0;
                for (double d = ahead; d > 12.0 && level < t->max_level; d *= 0.5) ++level;
                const uint32_t x = (uint32_t)(u * (double)t->width) >> level;
                const uint32_t y = (uint32_t)(v * (double)t->height) >> level;
                h->words[n++] = x | (y << 12) | ((level + AGES_VT_FEEDBACK_LEVEL_BIAS) << 24) | (t->table_id << 28);
            }
        }
    }
    if (n < VT_WORDS) h->words[n++] = AGES_VT_FEEDBACK_EMPTY;
    if (n < VT_WORDS) h->words[n++] = (15u << 28) | (3u << 24) | (frame % 7u); /* no such texture */
    return n;
}

static void apply_range(vt_host* h, const ages_vt_table_range* range)
{
    for (uint32_t i = 0; i < VT_TEXTURES; ++i) {
        vt_texture_host* t = &h->textures[i];
        if (t->handle.id != range->texture.id) continue;
        uint32_t offset = 0, width = t->width, height = t->height;
        for (uint32_t m = 0; m < range->mip; ++m) {
            offset += width * height;
            width = width > 1u ? width / 2u : 1u;
            height = height > 1u ? height / 2u : 1u;
        }
        for (uint32_t w = range->first; w < range->first + range->count; ++w) {
            const ages_vt_table_write* r = &h->writes[w];
            uint32_t x = 0, y = 0;
            for (uint32_t bit = 0; bit < 16u; ++bit) {
                x |= ((r->vaddress >> (2u * bit)) & 1u) << bit;
                y |= ((r->vaddress >> (2u * bit + 1u)) & 1u) << bit;
            }
            const uint32_t value = r->vlevel | ((uint32_t)(r->ptile & 0xffu) << 4) | ((uint32_t)(r->ptile >> 8) << 12);
            uint32_t size = (1u << r->vlog_size) >> range->mip;
            if (!size) size = 1u;
            x >>= range->mip;
            y >>= range->mip;
            for (uint32_t ty = y; ty < y + size && ty < height; ++ty)
                for (uint32_t tx = x; tx < x + size && tx < width; ++tx) t->table[offset + ty * width + tx] = value;
        }
    }
}

static ages_result edit(ages_cli_env* env, vt_host* h)
{
    const ages_vt_api* api = (const ages_vt_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    if (frame % 37u == 36u) {
        double cf, cr, a[3], b[3], lo[3], hi[3];
        camera(frame, &cf, &cr);
        scene_point(env->space, cf + 10.0, cr - 15.0, -10.0, a);
        scene_point(env->space, cf + 60.0, cr + 15.0, 10.0, b);
        for (int i = 0; i < 3; ++i) {
            lo[i] = a[i] < b[i] ? a[i] : b[i];
            hi[i] = a[i] < b[i] ? b[i] : a[i];
        }
        for (uint32_t i = 0; i < VT_TEXTURES; ++i)
            TRY(api->invalidate(ctx, h->vt, h->textures[i].handle, lo, hi,
                                (frame / 37u) % 2u ? AGES_VT_INVALIDATE_HIGH : AGES_VT_INVALIDATE_NORMAL));
    }
    if (frame == 200u || frame == 400u) { /* a pool too small for the view, then a large one again */
        TRY(api->texture_destroy(ctx, h->vt, h->textures[2].handle));
        TRY(api->pool_destroy(ctx, h->vt, h->pools[1]));
        h->pools[1].id = AGES_NULL_ID;
        TRY(make_texture(env, h, 2u, frame == 200u ? 4u : 12u));
    }
    if (frame == 300u) TRY(api->flush(ctx, h->vt));
    return AGES_OK;
}

static ages_result frame_step(ages_cli_env* env, void* state)
{
    vt_host* h = (vt_host*)state;
    const ages_vt_api* api = (const ages_vt_api*)env->system.api;
    ages_plugin_ctx* ctx = env->system.ctx;
    const uint32_t frame = env->frame;

    TRY(edit(env, h));
    const uint32_t words = feedback(h, frame);
    TRY(api->submit_feedback(ctx, h->vt, h->words, words, frame));

    ages_vt_frame_input in;
    memset(&in, 0, sizeof(in));
    in.size = sizeof(in);
    in.version = AGES_VT_FRAME_INPUT_VERSION;
    in.frame = (uint64_t)frame + 1u;
    double cf, cr;
    camera(frame, &cf, &cr);
    scene_point(env->space, cf, cr, 20.0, in.render_origin);

    ages_vt_frame_output out;
    memset(&out, 0, sizeof(out));
    out.size = sizeof(out);
    out.version = AGES_VT_FRAME_OUTPUT_VERSION;
    out.pages = h->pages;
    out.writes = h->writes;
    out.ranges = h->ranges;
    out.constants = h->constants;
    out.page_capacity = VT_PAGES;
    out.write_capacity = VT_WRITES;
    out.range_capacity = AGES_VT_MAX_TEXTURES * AGES_VT_MAX_LEVELS;
    out.constant_capacity = AGES_VT_MAX_TEXTURES;
    TRY(api->update(ctx, h->vt, &in, &out));

    for (uint32_t i = 0; i < out.range_count; ++i) apply_range(h, &out.ranges[i]);

    const uint32_t counts[7] = {out.page_count,     out.requested_pages, out.resident_pages, out.produced_pages,
                                out.throttled_pages, out.failed_pages,    out.invalid_words};
    ages_cli_trace(env, counts, sizeof(counts));
    ages_cli_trace(env, h->pages, (uint64_t)out.page_count * sizeof(h->pages[0]));
    ages_cli_trace(env, h->constants, (uint64_t)out.constant_count * sizeof(h->constants[0]));
    for (uint32_t i = 0; i < VT_TEXTURES; ++i) ages_cli_trace(env, h->textures[i].table, sizeof(h->textures[i].table));

    if (frame == VT_GOLDEN_FRAME) {
        printf("vt: observation hash after frame %u: %016" PRIx64 " (golden %016" PRIx64 ")\n", frame, env->trace,
               (uint64_t)VT_GOLDEN);
#if defined(__linux__) && defined(__x86_64__)
        if (VT_GOLDEN != 0ull && env->trace != VT_GOLDEN) return AGES_ERR_STATE;
#endif
    }
    return AGES_OK;
}

const ages_cli_scenario ages_cli_scenario_vt = {
    "vt", 0, sizeof(vt_host), 0, setup, frame_step, 0,
};
