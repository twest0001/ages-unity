// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_interp.cpp - sampling maths: TRANSFORM / F32 / STEP, shortest arc, teleport, and a
// fixed hash over many samples that every compiler and optimisation level must reproduce.
#include "replay_interp.hpp"
#include "test_host.h"

#include <math.h>
#include <string.h>

using namespace ages::replay;

namespace {

bool near(float a, float b) { return fabsf(a - b) <= 1e-6f; }

ages_transform xform(float qx, float qy, float qz, float qw, float px, float py, float pz, float s)
{
    ages_transform t;
    memset(&t, 0, sizeof(t));
    t.rot = {qx, qy, qz, qw};
    t.pos = {px, py, pz};
    t.scale = {s, s, s};
    return t;
}

ages_transform sample(const ages_transform& a, const ages_transform* b, float alpha, uint32_t mode)
{
    ages_transform out;
    interp_value(mode, (const uint8_t*)&a, (const uint8_t*)b, alpha, (uint8_t*)&out, sizeof(out));
    return out;
}

bool is(const ages_transform& t, float qz, float qw, float px, float s)
{
    return near(t.rot.x, 0) && near(t.rot.y, 0) && near(t.rot.z, qz) && near(t.rot.w, qw) &&
           near(t.pos.x, px) && near(t.scale.x, s) && near(t.scale.z, s);
}

uint64_t fnv(uint64_t h, const void* p, size_t n)
{
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

} // namespace

int main()
{
    // 0 and 90 degrees about z; positions 0 and 10; scale 1 and 3.
    const float s45 = 0.70710678f, s22 = 0.38268343f, c22 = 0.92387953f;
    const ages_transform a = xform(0, 0, 0, 1, 0, 0, 0, 1);
    const ages_transform b = xform(0, 0, s45, s45, 10, 0, 0, 3);
    const ages_transform neg_b = xform(0, 0, -s45, -s45, 10, 0, 0, 3);

    const ages_transform at0 = sample(a, &b, 0.0f, AGES_REPLAY_INTERP_TRANSFORM);
    T_CHECK(memcmp(&a, &at0, sizeof(a)) == 0);
    T_CHECK(is(sample(a, &b, 0.5f, AGES_REPLAY_INTERP_TRANSFORM), s22, c22, 5, 2));
    T_CHECK(is(sample(a, &b, 1.0f, AGES_REPLAY_INTERP_TRANSFORM), s45, s45, 10, 3));

    // Shortest arc: -b is the same rotation as b and must give the same path.
    T_CHECK(is(sample(a, &neg_b, 0.5f, AGES_REPLAY_INTERP_TRANSFORM), s22, c22, 5, 2));
    T_CHECK(is(sample(a, &neg_b, 1.0f, AGES_REPLAY_INTERP_TRANSFORM), s45, s45, 10, 3));

    // No next value (a teleport or interpolation off) and STEP hold the current value.
    T_CHECK(is(sample(a, nullptr, 0.5f, AGES_REPLAY_INTERP_TRANSFORM), 0, 1, 0, 1));
    T_CHECK(is(sample(a, &b, 0.5f, AGES_REPLAY_INTERP_STEP), 0, 1, 0, 1));

    // A zero rotation can't be normalised; the current one is kept.
    const ages_transform z = xform(0, 0, 0, 0, 2, 0, 0, 1);
    T_CHECK(is(sample(z, &z, 0.5f, AGES_REPLAY_INTERP_TRANSFORM), 0, 0, 2, 1));

    // F32 lanes, unaligned.
    uint8_t cur[13], next[13], out[13];
    const float fa[3] = {0.0f, -4.0f, 100.0f}, fb[3] = {1.0f, 4.0f, 100.0f};
    memcpy(cur + 1, fa, 12);
    memcpy(next + 1, fb, 12);
    interp_value(AGES_REPLAY_INTERP_F32, cur + 1, next + 1, 0.25f, out + 1, 12);
    float r[3];
    memcpy(r, out + 1, 12);
    T_CHECK(near(r[0], 0.25f) && near(r[1], -2.0f) && near(r[2], 100.0f));
    interp_value(AGES_REPLAY_INTERP_STEP, cur + 1, next + 1, 0.25f, out + 1, 12);
    T_CHECK(memcmp(out + 1, fa, 12) == 0);

    // Alpha.
    T_CHECK(interp_alpha(100, 200, 100) == 0.0f);
    T_CHECK(interp_alpha(100, 200, 150) == 0.5f);
    T_CHECK(interp_alpha(100, 200, 200) == 1.0f);
    T_CHECK(interp_alpha(100, 200, 300) == 1.0f);
    T_CHECK(interp_alpha(100, 200, 50) == 0.0f);
    T_CHECK(interp_alpha(100, 100, 100) == 0.0f);

    // Determinism: the same hash in every build.
    uint64_t h = 14695981039346656037ull;
    uint32_t rng = 12345u;
    auto unit = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return (float)(int32_t)(rng >> 8) / 8388608.0f - 1.0f;
    };
    for (int i = 0; i < 4096; ++i) {
        float v[16];
        for (int k = 0; k < 16; ++k) v[k] = unit(); // in order: argument evaluation order differs by compiler
        const ages_transform x = xform(v[0], v[1], v[2], v[3], v[4] * 1000, v[5] * 1000, v[6], v[7]);
        const ages_transform y = xform(v[8], v[9], v[10], v[11], v[12] * 1000, v[13] * 1000, v[14], v[15]);
        const float alpha = interp_alpha(0, 16667, (uint64_t)(i % 16668));
        const ages_transform o = sample(x, &y, alpha, AGES_REPLAY_INTERP_TRANSFORM);
        h = fnv(h, &o, sizeof(o));
        float f[2];
        interp_value(AGES_REPLAY_INTERP_F32, (const uint8_t*)&x.pos, (const uint8_t*)&y.pos, alpha, (uint8_t*)f, 8);
        h = fnv(h, f, sizeof(f));
    }
    printf("interp hash %016llx\n", (unsigned long long)h);
    T_CHECK(h == 0x80c540af27b241bbull); // same for clang -O0 and GCC -O3

    return t_finish("test_interp");
}
