// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/conditionaltable/ConditionalTable.cpp, controls/Controls.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Piecewise-linear tables: GUI -> raw controls, input buffer -> animated maps,
// and the inverse (raw -> GUI). Allocation-free versions of the source's
// precomputed interval and range maps.

#include "ages/epic/ages_facerig_epic.h"

namespace {

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

bool row_solves(const ages_facerig_map_row& row, const float* out, float* in_value)
{
    const float out_value = out[row.output];
    const float v = (out_value - row.cut) / row.slope; // slope 0 gives inf or NaN: both fail the range test
    if (!(row.from <= v && v <= row.to)) return false;
    *in_value = v;
    return true;
}

}  // namespace

void ages_facerig_epic_map_forward(const ages_facerig_map_row* rows, uint32_t row_count,
                                   const float* in, float* out, uint32_t out_count)
{
    for (uint32_t i = 0; i < out_count; ++i) out[i] = 0.0f;
    for (uint32_t r = 0; r < row_count; ++r) {
        const ages_facerig_map_row& row = rows[r];
        const float v = in[row.input];
        if (!(row.from <= v && v <= row.to)) continue;
        out[row.output] += row.slope * v + row.cut;
        // A hit ends its run of consecutive rows with the same input and output.
        while (r + 1 < row_count && rows[r + 1].input == row.input && rows[r + 1].output == row.output) ++r;
    }
    for (uint32_t i = 0; i < out_count; ++i) out[i] = clamp01(out[i]);
}

// Several rows can produce the same output value. As in the source: rows of one
// input are grouped by (from, to); the group with the most solvable rows wins,
// and its first solvable row gives the input.
void ages_facerig_epic_map_reverse(const ages_facerig_map_row* rows, uint32_t row_count,
                                   const float* out, float* in, uint32_t in_count)
{
    for (uint32_t i = 0; i < in_count; ++i) {
        in[i] = 0.0f;
        uint32_t best_count = 0;
        const ages_facerig_map_row* best = nullptr; // first row of the winning group
        for (uint32_t r = 0; r < row_count; ++r) {
            if (rows[r].input != i) continue;
            bool seen = false;
            for (uint32_t p = 0; p < r && !seen; ++p)
                seen = rows[p].input == i && rows[p].from == rows[r].from && rows[p].to == rows[r].to;
            if (seen) continue;
            if (!best) best = &rows[r];
            uint32_t count = 0;
            for (uint32_t q = r; q < row_count; ++q) {
                float v;
                if (rows[q].input == i && rows[q].from == rows[r].from && rows[q].to == rows[r].to &&
                    out[rows[q].output] != 0.0f && row_solves(rows[q], out, &v))
                    ++count;
            }
            if (count > best_count) {
                best_count = count;
                best = &rows[r];
            }
        }
        if (!best) continue;
        for (uint32_t q = 0; q < row_count; ++q) {
            float v;
            if (rows[q].input == i && rows[q].from == best->from && rows[q].to == best->to &&
                row_solves(rows[q], out, &v)) {
                in[i] = v;
                break;
            }
        }
    }
}
