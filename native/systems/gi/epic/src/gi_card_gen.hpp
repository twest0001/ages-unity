// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Developer/MeshUtilities/Private/MeshCardRepresentationUtilities.cpp
//           (surfel voxelisation, surfel visibility, cluster fitting, card output),
//           Engine/Source/Developer/MeshUtilities/Private/MeshRepresentationCommon.cpp (hemisphere
//           samples, two-sided rule), Engine/Source/Runtime/MeshUtilitiesCommon/Public/
//           MeshUtilitiesCommon.h (tangent basis), Engine/Source/Runtime/Core/Public/Math/
//           RandomStream.h, Engine/Source/Runtime/Engine/Private/MeshCardRepresentation.cpp (thresholds)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_GI_CARD_GEN_HPP
#define AGES_GI_CARD_GEN_HPP

#include "src/gi_rays.hpp"

namespace ages {
namespace gi {

struct CardGenParams {
    float units_per_cm;   // host units per centimetre: the source's constants are in cm
    uint32_t max_cards;   // 1..AGES_GI_MAX_CARDS_PER_MESH
    bool two_sided;       // every triangle two-sided: one box projection per direction
    float min_area;       // extra filter on a card's covered area, units^2
};

// Fits cards to `mesh` (built; front normal cross(e1, e2)) with the bounds lo..hi.
// `out` holds max_cards records; they come in direction order, most important first.
ages_result generate_mesh_cards(Host host, const RayMesh& mesh, const float lo[3], const float hi[3],
                                const CardGenParams& params, ages_gi_card* out, uint32_t* out_count);

}  // namespace gi
}  // namespace ages

#endif
