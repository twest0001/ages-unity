// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/joints/cpu/bpcm/, joints/cpu/CPUJointsEvaluator.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The compressed joint matrix: per group, blocks of 4 rows stored column-major,
// accumulated column by column so the SSE2 and scalar kernels agree bit for bit.

#include "ages/epic/ages_facerig_epic.h"

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

uint64_t ages_facerig_epic_block_value_count(uint32_t row_count, uint32_t col_count)
{
    return (uint64_t(row_count) + 3u) / 4u * 4u * col_count;
}

void ages_facerig_epic_block_values(const float* row_major, uint32_t row_count, uint32_t col_count,
                                    float* out_blocks)
{
    const uint64_t total = ages_facerig_epic_block_value_count(row_count, col_count);
    for (uint64_t i = 0; i < total; ++i) out_blocks[i] = 0.0f;
    for (uint32_t r = 0; r < row_count; ++r)
        for (uint32_t c = 0; c < col_count; ++c)
            out_blocks[uint64_t(r / 4u) * col_count * 4u + uint64_t(c) * 4u + r % 4u] =
                row_major[uint64_t(r) * col_count + c];
}

void ages_facerig_epic_joints(const ages_facerig_epic_rig* rig, uint32_t lod, const float* inputs,
                              float* attrs)
{
    for (uint32_t g = 0; g < rig->joint_group_count; ++g) {
        const ages_facerig_epic_joint_group& group = rig->joint_groups[g];
        const uint32_t rows = group.lod_row_counts[lod];
        const uint32_t cols = group.col_count;
        for (uint32_t first = 0; first < rows; first += 4u) {
            const float* v = group.values + uint64_t(first) * cols;
            float lane[4];
#if defined(__SSE2__)
            __m128 acc = _mm_setzero_ps();
            for (uint32_t c = 0; c < cols; ++c)
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(v + c * 4u), _mm_set1_ps(inputs[group.input_indices[c]])));
            _mm_storeu_ps(lane, acc);
#else
            lane[0] = lane[1] = lane[2] = lane[3] = 0.0f;
            for (uint32_t c = 0; c < cols; ++c)
                for (uint32_t k = 0; k < 4u; ++k) lane[k] += v[c * 4u + k] * inputs[group.input_indices[c]];
#endif
            for (uint32_t k = 0; k < 4u && first + k < rows; ++k) attrs[group.output_indices[first + k]] = lane[k];
        }
    }
}
