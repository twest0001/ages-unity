/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Compile check of the public materials header (check_materials_headers.sh). */
#include "ages/ages_materials.h"

AGES_STATIC_ASSERT(AGES_MAT_PARAM_HEADER_F4 * sizeof(ages_mat_f4) == sizeof(ages_mat_gpu_header), "header layout");
AGES_STATIC_ASSERT(AGES_MAT_PARAM_SLAB_F4 * sizeof(ages_mat_f4) == sizeof(ages_mat_gpu_slab), "slab layout");
AGES_STATIC_ASSERT(AGES_MAT_PARAM_BLEND_F4 * sizeof(ages_mat_f4) == sizeof(ages_mat_gpu_blend), "blend layout");
AGES_STATIC_ASSERT(AGES_MAT_MAX_PARAM_F4 ==
                       AGES_MAT_PARAM_HEADER_F4 + AGES_MAT_MAX_SLABS * AGES_MAT_PARAM_SLAB_F4 +
                           (AGES_MAT_MAX_SLABS - 1u) * AGES_MAT_PARAM_BLEND_F4,
                   "largest block");

int ages_materials_headers_check(void);
int ages_materials_headers_check(void) { return 0; }
