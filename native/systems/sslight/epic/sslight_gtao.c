// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/CompositionLighting/PostProcessAmbientOcclusion.cpp (GetGTAOShaderParameters)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <math.h>

#include "ages/epic/ages_sslight_epic.h"

#define SSL_PI 3.14159265358979323846f

void ages_sslight_epic_gtao_params(const ages_sslight_epic_gtao_input* in, ages_sslight_f4 out_gtao[5])
{
    static const float rots[6] = {60.0f, 300.0f, 180.0f, 240.0f, 120.0f, 0.0f};
    static const float offsets[4] = {0.1f, 0.6f, 0.35f, 0.85f};
    const uint32_t frame = in->frame;

    const float temporal_angle = rots[frame % 6u] * (SSL_PI / 360.0f);
    out_gtao[0].x = cosf(temporal_angle);
    out_gtao[0].y = sinf(temporal_angle);
    out_gtao[0].z = offsets[(frame / 6u) % 4u] * 0.25f;
    out_gtao[0].w = offsets[frame % 4u];

    float thickness = 1.0f - in->thickness_blend * in->thickness_blend;
    if (thickness < 0.0f) thickness = 0.0f;
    if (thickness > 0.99f) thickness = 0.99f;
    out_gtao[1].x = (float)frame;
    out_gtao[1].y = thickness;
    out_gtao[1].z = 0.0f;
    out_gtao[1].w = 0.0f;

    out_gtao[2].x = (float)in->dest_width;
    out_gtao[2].y = (float)in->dest_height;
    out_gtao[2].z = 1.0f / (float)in->dest_width;
    out_gtao[2].w = 1.0f / (float)in->dest_height;

    const float end = in->falloff_end;
    const float start = end * in->falloff_start_ratio;
    const float scale = 1.0f / (end * end - start * start);
    out_gtao[3].x = start;
    out_gtao[3].y = end;
    out_gtao[3].z = scale;
    out_gtao[3].w = -(start * start) * scale;

    const float num_angles = (float)in->num_angles;
    out_gtao[4].x = in->temporal_weight;
    out_gtao[4].y = num_angles;
    out_gtao[4].z = sinf(SSL_PI / num_angles);
    out_gtao[4].w = cosf(SSL_PI / num_angles);
}
