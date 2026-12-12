// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/Shadows/bend_sss_cpu.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Also: Copyright 2023 Sony Interactive Entertainment.
// Licensed under the Apache License, Version 2.0 (the "License"); you may not use
// this file except in compliance with the License. You may obtain a copy at
//     http://www.apache.org/licenses/LICENSE-2.0
// Unless required by applicable law or agreed to in writing, software distributed
// under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
// CONDITIONS OF ANY KIND, either express or implied. See the License for the
// specific language governing permissions and limitations under the License.
// Modified by AGES: C instead of C++, the AGES output struct, a dispatch bound check.

#include "ages/epic/ages_sslight_epic.h"

#define WAVE ((int32_t)AGES_SSLIGHT_BEND_WAVE_SIZE)

static int32_t min_i(int32_t a, int32_t b) { return a > b ? b : a; }
static int32_t max_i(int32_t a, int32_t b) { return a > b ? a : b; }

/* Light pixel coordinates far off screen are limited so the int casts stay defined. */
static float limit(float v)
{
    if (!(v >= -1.0e9f)) return -1.0e9f;
    return v > 1.0e9f ? 1.0e9f : v;
}

void ages_sslight_epic_bend_dispatch(const float light_clip[4], const int32_t viewport[2],
                                     const int32_t min_bounds[2], const int32_t max_bounds[2],
                                     int32_t expanded_z, ages_sslight_light_shadow* out)
{
    out->technique = AGES_SSLIGHT_TECHNIQUE_BEND;
    out->dispatch_count = 0u;

    float xy_light_w = light_clip[3];
    const float fp_limit = 0.000002f * (float)WAVE;
    if (xy_light_w >= 0.0f && xy_light_w < fp_limit) xy_light_w = fp_limit;
    else if (xy_light_w < 0.0f && xy_light_w > -fp_limit) xy_light_w = -fp_limit;

    out->light_coordinate[0] = limit(((light_clip[0] / xy_light_w) * 0.5f + 0.5f) * (float)viewport[0]);
    out->light_coordinate[1] = limit(((light_clip[1] / xy_light_w) * -0.5f + 0.5f) * (float)viewport[1]);
    out->light_coordinate[2] = light_clip[3] == 0.0f ? 0.0f : light_clip[2] / light_clip[3];
    out->light_coordinate[3] = light_clip[3] > 0.0f ? 1.0f : -1.0f;
    if (expanded_z) out->light_coordinate[2] = out->light_coordinate[2] * 0.5f + 0.5f;

    const int32_t light_x = (int32_t)(out->light_coordinate[0] + 0.5f);
    const int32_t light_y = (int32_t)(out->light_coordinate[1] + 0.5f);

    /* Bounds, inclusive and relative to the light. */
    const int32_t biased[4] = {
        min_bounds[0] - light_x,
        -(max_bounds[1] - light_y),
        max_bounds[0] - light_x,
        -(min_bounds[1] - light_y),
    };

    /* Four quadrants around the light, each a rectangle with a corner on it. */
    for (int32_t q = 0; q < 4; ++q) {
        const int32_t vertical = (q == 0 || q == 3);
        const int32_t bounds[4] = {
            max_i(0, ((q & 1) ? biased[0] : -biased[2])) / WAVE,
            max_i(0, ((q & 2) ? biased[1] : -biased[3])) / WAVE,
            max_i(0, (((q & 1) ? biased[2] : -biased[0]) + WAVE * (vertical ? 1 : 2) - 1)) / WAVE,
            max_i(0, (((q & 2) ? biased[3] : -biased[1]) + WAVE * (vertical ? 2 : 1) - 1)) / WAVE,
        };
        if (!((bounds[2] - bounds[0]) > 0 && (bounds[3] - bounds[1]) > 0)) continue;
        if (out->dispatch_count >= AGES_SSLIGHT_MAX_SHADOW_DISPATCHES) break;

        const int32_t bias_x = (q == 2 || q == 3) ? 1 : 0;
        const int32_t bias_y = (q == 1 || q == 3) ? 1 : 0;

        ages_sslight_dispatch* disp = &out->dispatches[out->dispatch_count++];
        disp->wave_count[0] = WAVE;
        disp->wave_count[1] = bounds[2] - bounds[0];
        disp->wave_count[2] = bounds[3] - bounds[1];
        disp->wave_offset[0] = ((q & 1) ? bounds[0] : -bounds[2]) + bias_x;
        disp->wave_offset[1] = ((q & 2) ? -bounds[3] : bounds[1]) + bias_y;

        /* The far corner of the quadrant: where the diagonal ray leaves the bounds. */
        int32_t axis_delta = biased[0] - biased[1];
        if (q == 1) axis_delta = biased[2] + biased[1];
        if (q == 2) axis_delta = -biased[0] - biased[3];
        if (q == 3) axis_delta = -biased[2] + biased[3];
        axis_delta = (axis_delta + WAVE - 1) / WAVE;

        if (axis_delta > 0 && out->dispatch_count < AGES_SSLIGHT_MAX_SHADOW_DISPATCHES) {
            ages_sslight_dispatch* disp2 = &out->dispatches[out->dispatch_count++];
            *disp2 = *disp;
            if (q == 0) { /* split on Y, the split is 1 larger on -x */
                disp2->wave_count[2] = min_i(disp->wave_count[2], axis_delta);
                disp->wave_count[2] -= disp2->wave_count[2];
                disp2->wave_offset[1] = disp->wave_offset[1] + disp->wave_count[2];
                disp2->wave_offset[0]--;
                disp2->wave_count[1]++;
            }
            if (q == 1) { /* split on X, the split is 1 larger on +y */
                disp2->wave_count[1] = min_i(disp->wave_count[1], axis_delta);
                disp->wave_count[1] -= disp2->wave_count[1];
                disp2->wave_offset[0] = disp->wave_offset[0] + disp->wave_count[1];
                disp2->wave_count[2]++;
            }
            if (q == 2) { /* split on X, the split is 1 larger on -y */
                disp2->wave_count[1] = min_i(disp->wave_count[1], axis_delta);
                disp->wave_count[1] -= disp2->wave_count[1];
                disp->wave_offset[0] += disp2->wave_count[1];
                disp2->wave_count[2]++;
                disp2->wave_offset[1]--;
            }
            if (q == 3) { /* split on Y, the split is 1 larger on +x */
                disp2->wave_count[2] = min_i(disp->wave_count[2], axis_delta);
                disp->wave_count[2] -= disp2->wave_count[2];
                disp->wave_offset[1] += disp2->wave_count[2];
                disp2->wave_count[1]++;
            }
            /* Remove if too small. */
            if (disp2->wave_count[1] <= 0 || disp2->wave_count[2] <= 0)
                *disp2 = out->dispatches[--out->dispatch_count];
            if (disp->wave_count[1] <= 0 || disp->wave_count[2] <= 0)
                *disp = out->dispatches[--out->dispatch_count];
        }
    }

    for (uint32_t i = 0; i < out->dispatch_count; ++i) {
        out->dispatches[i].wave_offset[0] *= WAVE;
        out->dispatches[i].wave_offset[1] *= WAVE;
    }
}
