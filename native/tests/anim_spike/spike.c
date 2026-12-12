/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_animspike - stub system for animation spike 0 (docs/systems/animation/spike0.md).
 *
 * It does inertialization-like and sampling-like quaternion and vector work behind
 * the real plugin ABI, so the engine binding can time the managed-to-native hop. It is a
 * measuring tool, not an animation system, and holds no ported code. */
#include <math.h>
#include <stddef.h>

#include "spike.h"

struct ages_plugin_ctx {
    const ages_host_api* host;
};

static ages_quat q_mul(ages_quat a, ages_quat b)
{
    ages_quat r;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    return r;
}

static ages_quat q_normalize(ages_quat q)
{
    const float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    const float inv = n > 1e-8f ? 1.0f / n : 0.0f;
    ages_quat r = {q.x * inv, q.y * inv, q.z * inv, n > 1e-8f ? q.w * inv : 1.0f};
    return r;
}

/* Share of the start offset left after `s` (0..1) of the blend: 1 at 0, 0 at 1,
 * with zero slope and curvature at both ends. */
static float falloff(float s)
{
    if (s >= 1.0f) return 0.0f;
    if (s <= 0.0f) return 1.0f;
    const float u = 1.0f - s;
    return u * u * u * (1.0f + 3.0f * s + 6.0f * s * s);
}

/* Offset a -> b shrunk by `k`, applied on top of b. */
static void blend_vec(const ages_vec3* from, const ages_vec3* to, float k, ages_vec3* out)
{
    const float dx = from->x - to->x, dy = from->y - to->y, dz = from->z - to->z;
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    const float scale = len > 1e-8f ? (len * k) / len : 0.0f;
    out->x = to->x + dx * scale;
    out->y = to->y + dy * scale;
    out->z = to->z + dz * scale;
}

static void process_bone(const ages_transform* src, const ages_transform* from, float k, ages_transform* out)
{
    const ages_quat conj = {-src->rot.x, -src->rot.y, -src->rot.z, src->rot.w};
    ages_quat diff = q_mul(from->rot, conj);
    if (diff.w < 0.0f) {
        diff.x = -diff.x;
        diff.y = -diff.y;
        diff.z = -diff.z;
        diff.w = -diff.w;
    }
    const float vlen = sqrtf(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
    ages_quat result = src->rot;
    if (vlen > 1e-8f) {
        const float half = atan2f(vlen, diff.w) * k;
        const float s = sinf(half) / vlen;
        const ages_quat scaled = {diff.x * s, diff.y * s, diff.z * s, cosf(half)};
        result = q_normalize(q_mul(scaled, src->rot));
    }
    ages_transform t = *src;
    t.rot = result;
    blend_vec(&from->pos, &src->pos, k, &t.pos);
    blend_vec(&from->scale, &src->scale, k, &t.scale);
    *out = t;
}

static void AGES_CALL spike_process_range(ages_plugin_ctx* ctx, const ages_spike_frame* f,
                                          uint32_t begin, uint32_t end, uint32_t worker_index)
{
    (void)worker_index;
    if (!ctx || !f || !f->src || !f->dst || !f->from) return;
    if (end > f->character_count) end = f->character_count;
    const float k = falloff(f->duration > 0.0f ? f->time / f->duration : 1.0f);
    for (uint32_t i = begin; i < end; ++i) {
        const size_t first = (size_t)i * f->bone_count;
        for (uint32_t b = 0; b < f->bone_count; ++b)
            process_bone(&f->src[first + b], &f->from[first + b], k, &f->dst[first + b]);
    }
}

static void AGES_CALL spike_sample_range(ages_plugin_ctx* ctx, const ages_spike_frame* f,
                                         uint32_t begin, uint32_t end, uint32_t worker_index)
{
    (void)worker_index;
    if (!ctx || !f || !f->src || !f->from) return;
    if (end > f->character_count) end = f->character_count;
    for (uint32_t i = begin; i < end; ++i) {
        const size_t first = (size_t)i * f->bone_count;
        for (uint32_t b = 0; b < f->bone_count; ++b) {
            /* Two keys per bone, like a decompressed clip: interpolate and normalise. */
            const float phase = f->time * 3.0f + (float)b * 0.37f + (float)i * 0.11f;
            const float a = 0.25f * sinf(phase), c = 0.25f * sinf(phase + 0.1f);
            const float alpha = phase - floorf(phase);
            const ages_quat k0 = {sinf(a * 0.5f), 0.0f, 0.0f, cosf(a * 0.5f)};
            const ages_quat k1 = {sinf(c * 0.5f), 0.0f, 0.0f, cosf(c * 0.5f)};
            const ages_quat mix = {k0.x + (k1.x - k0.x) * alpha, 0.0f, 0.0f, k0.w + (k1.w - k0.w) * alpha};
            ages_transform t = f->from[first + b];
            t.rot = q_normalize(mix);
            f->src[first + b] = t;
        }
    }
}

static const ages_spike_api g_api = {sizeof(ages_spike_api), 0u, spike_process_range, spike_sample_range};

static ages_result AGES_CALL spike_init(const ages_host_api* host, ages_plugin_ctx** out_ctx)
{
    if (!host || !out_ctx) return AGES_ERR_INVALID_ARG;
    ages_plugin_ctx* ctx = (ages_plugin_ctx*)host->mem_alloc(host->user, sizeof(*ctx), 16, AGES_MEM_GENERAL);
    if (!ctx) return AGES_ERR_OUT_OF_MEMORY;
    ctx->host = host;
    *out_ctx = ctx;
    return AGES_OK;
}

static void AGES_CALL spike_shutdown(ages_plugin_ctx* ctx)
{
    if (ctx) ctx->host->mem_free(ctx->host->user, ctx);
}

static ages_result AGES_CALL spike_query(ages_plugin_ctx* ctx, const char* key, int64_t* out_value)
{
    (void)ctx;
    (void)key;
    (void)out_value;
    return AGES_ERR_NOT_FOUND;
}

static const ages_plugin_desc g_desc = {
    sizeof(ages_plugin_desc), AGES_PLUGIN_DESC_VERSION, AGES_ABI_MAJOR, AGES_ABI_MINOR,
    "animspike", "spike0", 1u, 0u, 1u, 1u, AGES_CAP_BATCH_JOBS,
    spike_init, spike_shutdown, NULL, NULL, spike_query, &g_api,
};

AGES_PLUGIN_ENTRY(animspike)
{
    return host_abi_major == AGES_ABI_MAJOR ? &g_desc : NULL;
}
