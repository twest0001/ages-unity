// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchDatabase.cpp (search),
//           Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchIndex.cpp (cost and filters)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "search.hpp"

#include "../../src/pca.hpp"
#include "vptree.hpp"

namespace ages {
namespace motion {
namespace mm {

void CandidateList::offer(uint32_t pose, float cost)
{
    uint32_t at = size;
    while (at && (cost < items[at - 1].cost || (cost == items[at - 1].cost && pose < items[at - 1].pose))) --at;
    if (at >= capacity) return;
    if (size < capacity) ++size;
    for (uint32_t i = size - 1; i > at; --i) items[i] = items[i - 1];
    items[at] = SearchCandidate{pose, cost};
}

float pose_cost(const DatabaseView& db, const float* query, uint32_t pose)
{
    const uint32_t dims = db.head->dims;
    const float* values = db.values + uint64_t(pose) * dims;
    float sum = 0.0f;
    for (uint32_t d = 0; d < dims; ++d) {
        const float x = (values[d] - query[d]) * db.weights_sqrt[d];
        sum += x * x;
    }
    return sum + db.meta[pose].cost_addend;
}

bool pose_allowed_by_channels(const DatabaseView& db, const Channel* channels, uint32_t channel_count,
                              const float* query, uint32_t pose)
{
    const float* values = db.values + uint64_t(pose) * db.head->dims;
    for (uint32_t c = 0; c < channel_count; ++c) {
        if (channels[c].kind != AGES_MM_CH_FILTER_CROSSED_LEGS) continue;
        const uint32_t d = channels[c].data_offset;
        if (__builtin_fabsf(query[d] - values[d]) > kCrossedLegsTolerance) return false;
    }
    return true;
}

namespace {

struct Evaluator {
    const SearchRequest& request;
    SearchBest* best;
    bool changed = false;

    void consider(uint32_t pose)
    {
        const DatabaseView& db = *request.db;
        const PoseMeta& meta = db.meta[pose];
        if (meta.flags & kPoseBlockTransition) return;
        const float cost = pose_cost(db, request.query, pose);
        // Cheap rejection first; a candidate list wants every allowed pose.
        if (!request.candidates && !(cost <= best->cost)) return;
        if (!pose_allowed_by_channels(db, request.channels, request.channel_count, request.query, pose)) return;
        if (request.filter.excluded &&
            request.filter.excluded(request.filter.user, pose, db.ranges[meta.range]))
            return;
        if (request.candidates) request.candidates->offer(pose, cost);
        // best->pose may belong to another database searched earlier: on equal
        // cost the earlier database wins.
        if (cost < best->cost || (changed && cost == best->cost && int32_t(pose) < best->pose)) {
            best->cost = cost;
            best->pose = int32_t(pose);
            changed = true;
        }
    }
};

}  // namespace

bool search_database(const SearchRequest& request, SearchBest* best)
{
    const DatabaseView& db = *request.db;
    const DatabaseHead& head = *db.head;
    Evaluator e = {request, best};
    switch (head.search_mode) {
        case AGES_MM_SEARCH_PCA_KDTREE: {
            const uint32_t dims = head.dims, components = head.pca_components;
            float* weighted = request.projected + components;
            for (uint32_t d = 0; d < dims; ++d) weighted[d] = request.query[d] * db.weights_sqrt[d];
            pca_project(db.pca_mean, db.pca_projection, dims, components, weighted, request.projected);
            const uint32_t n = kd_search(db.kd_nodes, head.kd_node_count, db.kd_order, db.pca_values, components,
                                         request.projected, head.query_neighbors, request.neighbors);
            for (uint32_t i = 0; i < n; ++i) e.consider(db.kd_pose[request.neighbors[i].index]);
            break;
        }
        case AGES_MM_SEARCH_VPTREE: {
            const uint32_t n = vp_search(db.vp_nodes, head.vp_node_count, db.values, db.weights_sqrt, head.dims,
                                         request.query, head.query_neighbors, request.neighbors);
            for (uint32_t i = 0; i < n; ++i) e.consider(request.neighbors[i].index);
            break;
        }
        default:
            for (uint32_t pose = 0; pose < head.pose_count; ++pose) e.consider(pose);
            break;
    }
    return e.changed;
}

}  // namespace mm
}  // namespace motion
}  // namespace ages
