// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/riglogic/psdnet/PSDNetImpl.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Correctives: a weighted product of clamped inputs, capped at 1.

#include "ages/epic/ages_facerig_epic.h"

void ages_facerig_epic_correctives(const ages_facerig_epic_rig* rig, float* inputs)
{
    float* out = inputs + rig->raw_count;
    for (uint32_t c = 0; c < rig->corrective_count; ++c) {
        const ages_facerig_epic_corrective& cor = rig->correctives[c];
        float value = cor.term_count ? cor.weight : 0.0f;
        for (uint32_t t = 0; t < cor.term_count; ++t) {
            // Terms never name a corrective (checked at register), so clamping on
            // read equals the source's clamp pass before the products.
            float v = inputs[rig->corrective_inputs[cor.term_offset + t]];
            v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            value *= v;
        }
        out[c] = value < 1.0f ? value : 1.0f;
    }
}
