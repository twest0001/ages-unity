// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDRigidClustering.cpp (ReleaseClusterParticlesImpl, HandleConnectivityOnReleaseClusterParticle), Private/PhysicsProxy/GeometryCollectionPhysicsProxy.cpp (damage thresholds)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Differences from 5.9: contact strain goes to the piece whose shape was hit (5.9
// gives it to the child nearest the contact with propagation on, or every child
// touching it with propagation off); no maximum simulated level. A forced release
// (BreakParams::forced) is ours: it replays breaks decided elsewhere.

#include "ages/epic/ages_destruct_epic.h"

namespace ages::destruct::epic {

namespace {

// First edge whose node_a is >= node (edges are sorted by (node_a, node_b)).
uint32_t first_edge(const Asset& asset, uint32_t node)
{
    uint32_t lo = 0, hi = asset.edge_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (asset.edges[mid].node_a < node) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint32_t find_root(uint32_t* parent, uint32_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

// Does the subtree of `node` hold an anchored node? `stack` has node_count elements.
bool subtree_anchored(const Asset& asset, const NodeState& state, uint32_t node, uint32_t* stack)
{
    uint32_t top = 0;
    stack[top++] = node;
    while (top) {
        const uint32_t n = stack[--top];
        if (state.flags[n] & NODE_STATE_ANCHORED) return true;
        const ages_destruct_node& info = asset.nodes[n];
        for (uint32_t c = 0; c < info.child_count; ++c) stack[top++] = info.first_child + c;
    }
    return false;
}

} // namespace

float node_threshold(const Asset& asset, uint32_t node, float damage_scale, const uint32_t* member_slot)
{
    const ages_destruct_cook_desc& s = *asset.settings;
    const ages_destruct_node& n = asset.nodes[node];
    const float scale = damage_scale > 0.0f ? damage_scale : 1.0f;
    if (s.damage_model == AGES_DESTRUCT_DAMAGE_STRENGTH) {
        // Material strength times the area still holding the node to its siblings.
        float area = 0.0f;
        if (n.parent != AGES_DESTRUCT_INDEX_NONE) {
            const ages_destruct_node& p = asset.nodes[n.parent];
            for (uint32_t e = first_edge(asset, p.first_child); e < asset.edge_count; ++e) {
                const ages_destruct_edge& edge = asset.edges[e];
                if (edge.node_a >= p.first_child + p.child_count) break;
                if (edge.node_a != node && edge.node_b != node) continue;
                // 5.9 sums the areas of the connections the piece still has.
                if (member_slot && !member_slot[edge.node_a == node ? edge.node_b : edge.node_a]) continue;
                area += edge.area;
            }
        }
        return s.tensile_strength * area * scale;
    }
    const uint32_t count = s.threshold_count < AGES_DESTRUCT_THRESHOLD_LEVELS ? s.threshold_count : AGES_DESTRUCT_THRESHOLD_LEVELS;
    if (count == 0) return 0.0f;
    uint32_t index = n.level > 0 ? n.level - 1 : 0;
    if (index >= count) index = count - 1;
    return s.thresholds[index] * scale;
}

uint32_t evaluate_cluster(const Asset& asset, NodeState& state, uint32_t cluster_node,
                          const uint32_t* members, uint32_t member_count, const BreakParams& params,
                          uint32_t* out_members, Island* out_islands, uint32_t* scratch)
{
    const uint32_t n = asset.node_count;
    uint32_t* slot = scratch;             // node -> member position + 1
    uint32_t* parent = scratch + n;       // union-find over member positions
    uint32_t* island_of = scratch + 2 * n; // root position -> island index
    uint32_t* stack = scratch + 3 * n;
    const bool leaf_body = member_count == 1 && members[0] == cluster_node;

    uint32_t releases = 0;
    for (uint32_t i = 0; i < member_count; ++i) {
        const uint32_t m = members[i];
        slot[m] = i + 1;
        parent[i] = i;
    }

    // Release pass. state.strain keeps the evaluated value for the propagation pass;
    // out_members[i] holds a temporary "released" mark.
    for (uint32_t i = 0; i < member_count; ++i) {
        const uint32_t m = members[i];
        if (params.forced) {
            out_members[i] = !leaf_body && params.forced[m] && !(state.flags[m] & NODE_STATE_RELEASED) ? 1u : 0u;
            releases += out_members[i];
            continue;
        }
        const float strain = state.strain[m] > state.damage[m] ? state.strain[m] : state.damage[m];
        state.strain[m] = strain;
        state.damage[m] = 0.0f;
        out_members[i] = 0;
        if (leaf_body || (asset.nodes[m].flags & AGES_DESTRUCT_NODE_NO_BREAK)) continue;
        if (strain <= 0.0f || strain < node_threshold(asset, m, params.damage_scale, slot)) continue;
        if (params.max_releases && releases >= params.max_releases) {
            state.damage[m] = strain; // breaks on a later step
            continue;
        }
        out_members[i] = 1;
        ++releases;
    }

    // Edges between current members, as a range of the sorted edge list.
    uint32_t lowest = member_count ? members[0] : 0, highest = lowest;
    for (uint32_t i = 1; i < member_count; ++i) {
        if (members[i] < lowest) lowest = members[i];
        if (members[i] > highest) highest = members[i];
    }
    const uint32_t edge_begin = first_edge(asset, lowest);

    // Propagation through the connection graph, before connections are cut.
    if ((params.cook_flags & AGES_DESTRUCT_COOK_PROPAGATION) && !params.forced) {
        for (uint32_t i = 0; i < member_count; ++i) {
            const uint32_t m = members[i];
            const float strain = state.strain[m];
            if (strain <= 0.0f) continue;
            float share = 0.0f;
            if (params.break_factor > 0.0f && out_members[i]) {
                const float remaining = strain - node_threshold(asset, m, params.damage_scale, slot);
                if (remaining > 0.0f) {
                    uint32_t degree = 0;
                    for (uint32_t e = edge_begin; e < asset.edge_count && asset.edges[e].node_a <= highest; ++e) {
                        const ages_destruct_edge& edge = asset.edges[e];
                        if ((edge.node_a == m && slot[edge.node_b]) || (edge.node_b == m && slot[edge.node_a])) ++degree;
                    }
                    if (degree) share = params.break_factor * remaining / float(degree);
                }
            } else if (params.shock_factor > 0.0f) {
                share = params.shock_factor * strain;
            }
            if (share <= 0.0f) continue;
            for (uint32_t e = edge_begin; e < asset.edge_count && asset.edges[e].node_a <= highest; ++e) {
                const ages_destruct_edge& edge = asset.edges[e];
                uint32_t sibling = AGES_DESTRUCT_INDEX_NONE;
                if (edge.node_a == m && slot[edge.node_b]) sibling = edge.node_b;
                else if (edge.node_b == m && slot[edge.node_a]) sibling = edge.node_a;
                if (sibling != AGES_DESTRUCT_INDEX_NONE && share > state.damage[sibling]) state.damage[sibling] = share;
            }
        }
    }

    // Connected pieces of what is left. The smaller position is always the root.
    if (releases || params.split_unreleased) {
        for (uint32_t e = edge_begin; e < asset.edge_count && asset.edges[e].node_a <= highest; ++e) {
            const uint32_t a = slot[asset.edges[e].node_a];
            const uint32_t b = slot[asset.edges[e].node_b];
            if (!a || !b || out_members[a - 1] || out_members[b - 1]) continue;
            const uint32_t ra = find_root(parent, a - 1);
            const uint32_t rb = find_root(parent, b - 1);
            if (ra < rb) parent[rb] = ra;
            else if (rb < ra) parent[ra] = rb;
        }
    } else {
        for (uint32_t i = 0; i < member_count; ++i) parent[i] = 0;
    }

    // Islands in order of their first member; count, then place.
    uint32_t island_count = 0;
    for (uint32_t i = 0; i < member_count; ++i) {
        const uint32_t root = find_root(parent, i);
        if (root == i) {
            island_of[i] = island_count;
            out_islands[island_count] = Island{0, 0, out_members[i] ? ISLAND_RELEASED : 0u};
            ++island_count;
        }
        Island& island = out_islands[island_of[root]];
        ++island.count;
        if (!(island.flags & ISLAND_ANCHORED) && subtree_anchored(asset, state, members[i], stack))
            island.flags |= ISLAND_ANCHORED;
    }
    uint32_t first = 0;
    for (uint32_t k = 0; k < island_count; ++k) {
        out_islands[k].first = first;
        first += out_islands[k].count;
        out_islands[k].count = 0;
    }
    for (uint32_t i = 0; i < member_count; ++i) {
        Island& island = out_islands[island_of[find_root(parent, i)]];
        out_members[island.first + island.count++] = members[i];
    }

    for (uint32_t i = 0; i < member_count; ++i) slot[members[i]] = 0;
    return island_count;
}

} // namespace ages::destruct::epic
