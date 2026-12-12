// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/bend_sss_gpu.ush (ComputeWavefrontExtents)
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
// Modified by AGES: only the pixel placement, in C, so tests can check on the CPU
// which pixels a dispatch list writes.

#include <math.h>
#include <stdlib.h>

#include "ages/epic/ages_sslight_epic.h"

#define WAVE ((int32_t)AGES_SSLIGHT_BEND_WAVE_SIZE)

static int32_t sign_i(int32_t v) { return (v > 0) - (v < 0); }
static float lerp_f(float a, float b, float t) { return a + (b - a) * t; }

void ages_sslight_epic_bend_pixel(const float light_coordinate[4], const int32_t wave_offset[2],
                                  int32_t group_x, int32_t group_y, int32_t group_z, int32_t thread,
                                  int32_t out_pixel[2])
{
    int32_t x = group_y * WAVE + wave_offset[0];
    int32_t y = group_z * WAVE + wave_offset[1];

    const float light_x = floorf(light_coordinate[0]) + 0.5f;
    const float light_y = floorf(light_coordinate[1]) + 0.5f;
    const float fraction_x = light_coordinate[0] - light_x;
    const float fraction_y = light_coordinate[1] - light_y;
    const int reverse = light_coordinate[3] > 0.0f;

    const int32_t sx = sign_i(x), sy = sign_i(y);
    const int horizontal = abs(x + sy) < abs(y - sx);
    const int32_t axis_x = horizontal ? sy : 0;
    const int32_t axis_y = horizontal ? 0 : -sx;
    x += axis_x * group_x;
    y += axis_y * group_x;

    const float xf = (float)x, yf = (float)y;
    const int x_major = fabsf(xf) > fabsf(yf);
    const float major = x_major ? xf : yf;
    const float start = fabsf(major);
    const float end = start - (float)WAVE;
    float fraction = x_major ? fraction_x : fraction_y;
    if (major > 0.0f) fraction = -fraction;

    const float start_x = xf + light_x, start_y = yf + light_y;
    const float t_end = (end + fraction) / (start + fraction);
    const float end_x = lerp_f(light_coordinate[0], start_x, t_end);
    const float end_y = lerp_f(light_coordinate[1], start_y, t_end);

    const float step = (float)(thread ^ (reverse ? 0 : WAVE - 1)) / (float)WAVE;
    out_pixel[0] = (int32_t)floorf(lerp_f(start_x, end_x, step));
    out_pixel[1] = (int32_t)floorf(lerp_f(start_y, end_y, step));
}
