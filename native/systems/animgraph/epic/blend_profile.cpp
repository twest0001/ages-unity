// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/BlendProfile.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From UBlendProfile::CalculateBoneWeight. Changed: one call writes the incoming
// side's alpha for every bone of a two-way blend; the caller passes the already
// eased alpha, so a TIME factor stretches the eased value (the original eases
// after scaling); no begin value for interrupted blends; WEIGHT factors are
// normalized here against the outgoing side.
#include "../src/media_blob.hpp"
#include "ages/animcore/math.hpp"

namespace ages {
namespace animgraph {

void blend_profile_alphas(const anim::Registry& registry, ages_asset_id profile, float alpha,
                          uint32_t bone_count, float* out)
{
    alpha = anim::saturate(alpha);
    for (uint32_t b = 0; b < bone_count; ++b) out[b] = alpha;
    const ProfileView* p = profile ? find_profile(registry, profile) : nullptr;
    if (!p) return;
    for (uint32_t i = 0; i < p->h->entry_count; ++i) {
        const uint32_t bone = uint32_t(p->bones[i]);
        if (bone >= bone_count) continue;
        const float factor = p->factors[i];
        if (p->h->mode == AGES_BLEND_PROFILE_TIME) {
            if (factor < 1.0f - 0.00001f) out[bone] = anim::saturate(alpha / factor);
        } else {
            const float incoming = alpha * factor;
            const float total = incoming + (1.0f - alpha);
            out[bone] = total > 0.00001f ? incoming / total : alpha;
        }
    }
}

}  // namespace animgraph
}  // namespace ages
