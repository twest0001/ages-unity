// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Renderer/Private/VT/VirtualTexturePhysicalSpace.cpp
//           (FVirtualTexturePhysicalSpace::UpdateResidencyTracking)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ages/epic/ages_vt_epic.h"

/* num_pages: usable slots of the pool. num_visible: slots used within
 * page_free_threshold frames, locked ones included. */
void ages_vt_epic_residency(float* mip_bias, uint32_t* last_oversubscribed, uint32_t frame, uint32_t num_pages,
                            uint32_t num_locked, uint32_t num_visible, const ages_vt_quality* quality)
{
    float locked, visible, bias = *mip_bias;
    if (num_pages == 0) {
        *mip_bias = 0.0f;
        return;
    }
    locked = (float)num_locked / (float)num_pages;
    visible = (float)num_visible / (float)num_pages;

    if (bias > 0.0f && visible < quality->residency_lower_bound)
        bias -= quality->residency_adjustment_rate * (quality->residency_lower_bound - visible);
    else if (visible > quality->residency_upper_bound)
        bias += quality->residency_adjustment_rate * (visible - quality->residency_upper_bound);

    if (bias > 0.0f)
        *last_oversubscribed = frame;

    if (!(bias >= 0.0f))
        bias = 0.0f;
    if (bias > quality->residency_max_mip_bias)
        bias = quality->residency_max_mip_bias;

    if (!(quality->flags & AGES_VT_QUALITY_RESIDENCY_MIP_BIAS) || locked > quality->residency_locked_upper_bound)
        bias = 0.0f;
    *mip_bias = bias;
}
