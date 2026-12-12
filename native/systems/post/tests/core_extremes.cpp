// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Finite but hostile inputs must give finite constants and outputs.
#include "core_test.hpp"

namespace {
uint32_t state = 0x9E3779B9u;
uint32_t next()
{
    state = state * 1664525u + 1013904223u;
    return state >> 8;
}
float wild()
{
    static const float values[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, 100.0f, 1e-30f, 1e30f, -1e30f, 3.14159f};
    return values[next() % 10u];
}
void scramble(void* data, uint64_t size) // every member of the blocks is 4 bytes
{
    float* p = static_cast<float*>(data);
    for (uint64_t i = 0; i < size / 4u; ++i)
        if (next() % 4u == 0u) p[i] = wild();
}
void check_finite(const void* data, uint64_t size)
{
    const float* p = static_cast<const float*>(data);
    for (uint64_t i = 0; i < size / 4u; ++i) CHECK(isfinite(p[i]));
}
} // namespace

int main()
{
    static const uint32_t dims[] = {0u, 1u, 7u, 1920u, 100000u};
    for (int n = 0; n < 20000; ++n) {
        Frame f;
        f.settings.features = next() % 32u;
        scramble(&f.settings.exposure, sizeof(f.settings.exposure));
        scramble(&f.settings.local_exposure, sizeof(f.settings.local_exposure));
        scramble(&f.settings.depth_of_field, sizeof(f.settings.depth_of_field));
        scramble(&f.settings.bloom, sizeof(f.settings.bloom));
        scramble(&f.settings.flares, sizeof(f.settings.flares));
        f.input.view_width = f.input.buffer_width = dims[next() % 5u];
        f.input.view_height = f.input.buffer_height = dims[next() % 5u];
        f.input.horizontal_fov = wild();
        f.input.delta_time = wild();
        f.input.last_exposure = wild();
        f.input.flags = next() % 4u;
        f.run();
        check_finite(&f.constants, sizeof(f.constants));
        CHECK(isfinite(f.out.exposure) && isfinite(f.out.exposure_ev100));
        CHECK(isfinite(f.out.max_foreground_coc_px) && isfinite(f.out.max_background_coc_px));
        CHECK(isfinite(post_core_coc_radius_px(&f.settings.depth_of_field, &f.input, wild())));
        CHECK(isfinite(post_core_local_exposure_gain(&f.settings, wild())));
    }
    return 0;
}
