// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/VT/VirtualTextureScalability.cpp (console variable defaults) and
//           Engine/Source/Runtime/Renderer/Private/VT/VirtualTexturePhysicalSpace.cpp (residency defaults)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <string.h>

#include "ages/epic/ages_vt_epic.h"

void ages_vt_epic_default_quality(ages_vt_quality* out)
{
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->version = AGES_VT_QUALITY_VERSION;
    out->max_uploads_per_frame = 2;                /* r.VT.MaxUploadsPerFrame */
    out->max_uploads_per_frame_editor = 32;        /* r.VT.MaxUploadsPerFrameInEditor */
    out->max_pages_produced_per_frame = 32;        /* r.VT.MaxTilesProducedPerFrame */
    out->max_pages_produced_per_frame_editor = 500;/* r.VT.MaxTilesProducedPerFrameInEditor */
    out->max_continuous_updates = 1;               /* r.VT.MaxContinuousUpdatesPerFrame */
    out->max_continuous_updates_editor = 8;        /* r.VT.MaxContinuousUpdatesPerFrameInEditor */
    out->page_free_threshold = 15;                 /* r.VT.PageFreeThreshold */
    out->max_anisotropy = 8;                       /* r.VT.MaxAnisotropy */
    out->residency_lower_bound = 0.95f;            /* r.VT.Residency.LowerBound */
    out->residency_upper_bound = 0.95f;            /* r.VT.Residency.UpperBound */
    out->residency_locked_upper_bound = 0.65f;     /* r.VT.Residency.LockedUpperBound */
    out->residency_adjustment_rate = 0.2f;         /* r.VT.Residency.AdjustmentRate */
    out->residency_max_mip_bias = 4.0f;            /* r.VT.Residency.MaxMipMapBias */
    out->mip_bias = 0.0f;
    /* UE enables residency bias per pool, off unless a project turns it on. */
    out->flags = AGES_VT_QUALITY_RESIDENCY_MIP_BIAS | AGES_VT_QUALITY_PREFETCH |
                 AGES_VT_QUALITY_SORT_BY_PRIORITY;
}

static uint32_t vt_clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* NaN falls to lo. */
static float vt_clamp_f(float v, float lo, float hi)
{
    return !(v >= lo) ? lo : v > hi ? hi : v;
}

void ages_vt_epic_clamp_quality(ages_vt_quality* q)
{
    const uint32_t many = 1u << 16;
    q->max_uploads_per_frame = vt_clamp_u32(q->max_uploads_per_frame, 1, many);
    q->max_uploads_per_frame_editor = vt_clamp_u32(q->max_uploads_per_frame_editor, 1, many);
    q->max_pages_produced_per_frame = vt_clamp_u32(q->max_pages_produced_per_frame, 1, many);
    q->max_pages_produced_per_frame_editor = vt_clamp_u32(q->max_pages_produced_per_frame_editor, 1, many);
    q->max_continuous_updates = vt_clamp_u32(q->max_continuous_updates, 0, many);
    q->max_continuous_updates_editor = vt_clamp_u32(q->max_continuous_updates_editor, 0, many);
    q->page_free_threshold = vt_clamp_u32(q->page_free_threshold, 0, many);
    q->max_anisotropy = vt_clamp_u32(q->max_anisotropy, 1, 16);
    q->residency_lower_bound = vt_clamp_f(q->residency_lower_bound, 0.0f, 1.0f);
    q->residency_upper_bound = vt_clamp_f(q->residency_upper_bound, 0.0f, 1.0f);
    q->residency_locked_upper_bound = vt_clamp_f(q->residency_locked_upper_bound, 0.0f, 1.0f);
    q->residency_adjustment_rate = vt_clamp_f(q->residency_adjustment_rate, 0.0f, 16.0f);
    q->residency_max_mip_bias = vt_clamp_f(q->residency_max_mip_bias, 0.0f, 12.0f);
    q->mip_bias = vt_clamp_f(q->mip_bias + 12.0f, 0.0f, 24.0f) - 12.0f;
    q->flags &= AGES_VT_QUALITY_RESIDENCY_MIP_BIAS | AGES_VT_QUALITY_PREFETCH |
                AGES_VT_QUALITY_SORT_BY_PRIORITY;
    q->_pad0 = 0;
}
