// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The Bend dispatch list must write every viewport pixel (bar the one under the light), for lights on screen,
// far off screen and behind the camera.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "ages/epic/ages_sslight_epic.h"

int main()
{
    const int32_t viewports[][2] = {{64, 64}, {320, 180}, {333, 187}, {65, 640}};
    // Light positions as clip x, y, z, w.
    const float lights[][4] = {{0.0f, 0.0f, 0.5f, 1.0f},    {-0.97f, 0.91f, 0.5f, 1.0f}, {2.5f, 0.2f, 0.5f, 1.0f},
                               {-0.3f, -7.0f, 0.5f, 1.0f},  {40.0f, 30.0f, 0.5f, 1.0f},  {0.2f, 0.4f, 0.5f, -1.0f},
                               {1.0f, 0.0f, 0.0f, 0.0f},    {0.0f, -1.0f, 0.0f, 0.0f},   {0.33f, 0.77f, 0.1f, 0.9f}};
    int failures = 0;
    for (const auto& view : viewports) {
        for (const auto& light : lights) {
            ages_sslight_light_shadow out;
            memset(&out, 0, sizeof(out));
            const int32_t bounds_min[2] = {0, 0};
            ages_sslight_epic_bend_dispatch(light, view, bounds_min, view, 0, &out);

            std::vector<uint32_t> writes(size_t(view[0]) * size_t(view[1]), 0u);
            for (uint32_t d = 0; d < out.dispatch_count; ++d) {
                const ages_sslight_dispatch& disp = out.dispatches[d];
                for (int32_t gz = 0; gz < disp.wave_count[2]; ++gz)
                    for (int32_t gy = 0; gy < disp.wave_count[1]; ++gy)
                        for (int32_t gx = 0; gx < disp.wave_count[0]; ++gx)
                            for (int32_t t = 0; t < int32_t(AGES_SSLIGHT_BEND_WAVE_SIZE); ++t) {
                                int32_t p[2];
                                ages_sslight_epic_bend_pixel(out.light_coordinate, disp.wave_offset, gx, gy, gz, t, p);
                                if (p[0] >= 0 && p[1] >= 0 && p[0] < view[0] && p[1] < view[1])
                                    ++writes[size_t(p[1]) * size_t(view[0]) + size_t(p[0])];
                            }
            }
            size_t missed = 0, repeated = 0;
            // The pixel under the light has a zero-length ray and the Bend wavefronts
            // do not write it (the source behaves the same); every other pixel counts.
            const float lx = floorf(out.light_coordinate[0]), ly = floorf(out.light_coordinate[1]);
            for (size_t i = 0; i < writes.size(); ++i) {
                const bool under_light = float(i % size_t(view[0])) == lx && float(i / size_t(view[0])) == ly;
                missed += writes[i] == 0u && !under_light;
                repeated += writes[i] > 1u;
            }
            if (missed) ++failures;
            printf("%dx%d light (%g, %g, %g, %g): %u dispatches, %zu missed, %zu written twice or more\n", view[0],
                   view[1], light[0], light[1], light[2], light[3], out.dispatch_count, missed, repeated);
        }
    }
    printf(failures ? "AGES-FAIL sslight bend coverage\n" : "AGES-PASS sslight bend coverage\n");
    return failures ? 1 : 0;
}
