// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Private/Elements/PCGSpatialNoise.cpp, Public/Elements/PCGSpatialNoise.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// The 2D noise functions of the spatial noise node.
#ifndef AGES_PCG_EPIC_NOISE_HPP
#define AGES_PCG_EPIC_NOISE_HPP

#include "epic/data/math.hpp"

namespace ages {
namespace pcg {

double noise_perlin2(Vec2 p, int32_t iterations);
double noise_caustic2(Vec2 p, int32_t iterations);
double noise_fbm2(Vec2 p, int32_t iterations);
double noise_contrast(double value, double contrast);

struct Voronoi {
    double distance_to_edge;
    double id;
    Vec2 edge_direction;  // toward the nearest edge
};
// Tiling lattice: cells within `blend` of the border repeat with period
// `resolution` from `edge_offset`; interior cells are offset by `interior`.
struct VoronoiTiling {
    bool enabled;
    int32_t resolution, blend;
    int32_t edge_offset[2], interior_offset[2];
};
Voronoi noise_voronoi2(Vec2 p, double randomness, const VoronoiTiling& tiling);

}  // namespace pcg
}  // namespace ages

#endif
