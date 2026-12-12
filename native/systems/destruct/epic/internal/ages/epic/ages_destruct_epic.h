// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/{Public,Private}/Chaos/PBDRigidClustering*.{h,cpp},
//           Chaos/{Public,Private}/Field/FieldSystemNodes.{h,cpp},
//           GeometryCollectionEngine/Private/GeometryCollection/GeometryCollectionEngineRemoval.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Internal interface between the ported runtime algorithms (epic/) and our glue
// (src/). Flat arrays only; nothing here allocates. Track A owns both sides and
// may extend it; Track B (fracture) does not use it.
#pragma once

#include "ages/ages_destruct.h"
#include "ages/core/rng.hpp"

namespace ages::destruct::epic {

// A registered asset, pointing into the library's validated copy of the blob.
struct Asset {
    const ages_destruct_cook_desc* settings;
    const ages_destruct_node* nodes;
    const ages_destruct_edge* edges;          // sorted by (node_a, node_b)
    const ages_vec3* hull_points;
    uint32_t node_count;
    uint32_t edge_count;
};

// Per node of one object (arrays of node_count).
struct NodeState {
    uint8_t* flags;      // NODE_STATE_*
    float* damage;       // propagated strain waiting for the next evaluation
    float* strain;       // this step: collision or applied (the caller keeps the maximum and clears it)
};
inline constexpr uint8_t NODE_STATE_RELEASED = 1u;  // no longer part of its parent's body
inline constexpr uint8_t NODE_STATE_ANCHORED = 2u;
inline constexpr uint8_t NODE_STATE_REMOVED = 4u;

// One group of still-connected members after a break.
struct Island {
    uint32_t first;      // into out_members
    uint32_t count;
    uint32_t flags;      // ISLAND_*
};
inline constexpr uint32_t ISLAND_RELEASED = 1u;  // a single released node: it becomes its own cluster
inline constexpr uint32_t ISLAND_ANCHORED = 2u;  // stays kinematic

struct BreakParams {
    float damage_scale;
    float break_factor;
    float shock_factor;
    uint32_t cook_flags;           // AGES_DESTRUCT_COOK_*
    uint32_t max_releases;         // 0 = unlimited
    bool split_unreleased;         // find islands even if nothing is released (ours, not 5.9)
    const uint8_t* forced;         // non-null: release exactly the members marked here, no threshold and no
                                   // propagation; strain and damage are left as they are (ours, for replication)
};

// Strain threshold of a node (5.9 damage models), times damage_scale. For
// DAMAGE_STRENGTH it is a force over the connected area; member_slot (non-zero for
// nodes still in the body) restricts the area to live connections, null counts all.
float node_threshold(const Asset& asset, uint32_t node, float damage_scale, const uint32_t* member_slot = nullptr);

// Releases and island split for one body (cluster node + attached members, in
// shape order). Writes a permutation of the members, grouped by island, to
// out_members[member_count] and the groups to out_islands[member_count]. Returns
// the island count; 1 island with no released node means nothing changed.
// `scratch` has 4 * node_count elements; the first node_count are zero on entry
// and are left zero. Deterministic: member order, then edge order.
uint32_t evaluate_cluster(const Asset& asset, NodeState& state, uint32_t cluster_node,
                          const uint32_t* members, uint32_t member_count, const BreakParams& params,
                          uint32_t* out_members, Island* out_islands, uint32_t* scratch);

// Field evaluation over `count` positions. nodes[node_count - 1] is the result.
// `scratch` has node_count * count * 3 floats. is_vector reports the result type.
bool field_is_vector(const ages_destruct_field_node* nodes, uint32_t node_count);
void evaluate_field(const ages_destruct_field_node* nodes, uint32_t node_count, uint64_t seed,
                    const ages_vec3* positions, uint32_t count, float* out, float* scratch,
                    uint32_t first_sample = 0); // index of positions[0] in the whole sample set (random vectors)

// Radial fracture: the Voronoi sites of the radial tool. Writes
// radial_steps * angular_steps sites around `center` in the plane normal to
// `axis`; angle_offsets is scratch of angular_steps floats.
void radial_sites(ages_vec3 center, ages_vec3 axis, float radius, uint32_t radial_steps, uint32_t angular_steps,
                  float jitter, Rng& rng, ages_vec3* out, float* angle_offsets);

// Removal (sleep and break timers, then shrink).
struct RemovalState {
    float asleep_time;
    float broken_time;
    float removing_time;           // < 0 until removal starts
};
// Advances one released node; returns its scale in [0, 1] (0 = remove now).
float advance_removal(const ages_destruct_cook_desc& settings, uint64_t node_seed, bool asleep, float dt, RemovalState& state);

// 5.9 defaults converted to host units (strain = UE value * 0.01 / meters_per_unit).
void default_cook(float meters_per_unit, ages_destruct_cook_desc* out);

} // namespace ages::destruct::epic
