// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_interp.cpp - sampling maths of the player (AGES own code, track R3).
#include "replay_interp.hpp"

#include <string.h>

namespace ages {
namespace replay {

namespace {

// IEEE-exact on every target (an instruction, or the correctly rounded library call).
inline float exact_sqrtf(float v) { return __builtin_sqrtf(v); }

// Written as (1-t)*a + t*b so that t == 0 and t == 1 give the end values exactly.
inline float lerpf(float a, float b, float t) { return (1.0f - t) * a + t * b; }

} // namespace

float interp_alpha(uint64_t t0_us, uint64_t t1_us, uint64_t playhead_us)
{
    if (t1_us <= t0_us || playhead_us <= t0_us) return 0.0f;
    if (playhead_us >= t1_us) return 1.0f;
    return (float)((double)(playhead_us - t0_us) / (double)(t1_us - t0_us));
}

void interp_transform(const ages_transform& a, const ages_transform& b, float alpha, ages_transform* out)
{
    ages_quat q = b.rot;
    const float dot = a.rot.x * q.x + a.rot.y * q.y + a.rot.z * q.z + a.rot.w * q.w;
    if (dot < 0.0f) { q.x = -q.x; q.y = -q.y; q.z = -q.z; q.w = -q.w; }

    ages_transform r;
    memset(&r, 0, sizeof(r));
    r.rot.x = lerpf(a.rot.x, q.x, alpha);
    r.rot.y = lerpf(a.rot.y, q.y, alpha);
    r.rot.z = lerpf(a.rot.z, q.z, alpha);
    r.rot.w = lerpf(a.rot.w, q.w, alpha);
    const float len2 = r.rot.x * r.rot.x + r.rot.y * r.rot.y + r.rot.z * r.rot.z + r.rot.w * r.rot.w;
    if (len2 > 1e-12f && len2 < 1e30f) { // a recorded all-zero or non-finite rotation keeps a
        const float inv = 1.0f / exact_sqrtf(len2);
        r.rot.x *= inv; r.rot.y *= inv; r.rot.z *= inv; r.rot.w *= inv;
    } else {
        r.rot = a.rot;
    }
    r.pos.x = lerpf(a.pos.x, b.pos.x, alpha);
    r.pos.y = lerpf(a.pos.y, b.pos.y, alpha);
    r.pos.z = lerpf(a.pos.z, b.pos.z, alpha);
    r.scale.x = lerpf(a.scale.x, b.scale.x, alpha);
    r.scale.y = lerpf(a.scale.y, b.scale.y, alpha);
    r.scale.z = lerpf(a.scale.z, b.scale.z, alpha);
    *out = r;
}

void interp_f32(const uint8_t* a, const uint8_t* b, float alpha, uint8_t* out, uint32_t size)
{
    for (uint32_t i = 0; i + 4 <= size; i += 4) {
        float x, y;
        memcpy(&x, a + i, 4);
        memcpy(&y, b + i, 4);
        const float r = lerpf(x, y, alpha);
        memcpy(out + i, &r, 4);
    }
}

void interp_value(uint32_t interp, const uint8_t* cur, const uint8_t* next, float alpha,
                  uint8_t* out, uint32_t size)
{
    // alpha 0 copies: the recorded bytes come back unchanged (no renormalisation).
    if (next != nullptr && alpha > 0.0f) {
        if (interp == AGES_REPLAY_INTERP_TRANSFORM && size == sizeof(ages_transform)) {
            ages_transform a, b, r;
            memcpy(&a, cur, sizeof(a));
            memcpy(&b, next, sizeof(b));
            interp_transform(a, b, alpha, &r);
            memcpy(out, &r, sizeof(r));
            return;
        }
        if (interp == AGES_REPLAY_INTERP_F32 && (size & 3u) == 0) {
            interp_f32(cur, next, alpha, out, size);
            return;
        }
    }
    memcpy(out, cur, size);
}

} // namespace replay
} // namespace ages
