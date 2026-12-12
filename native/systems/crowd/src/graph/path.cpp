// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Shortest lane sequence between two points on the graph (Dijkstra over lanes,
// following outgoing and adjacent links). Ties go to the lower lane index.

#include "graph.h"

namespace ages {
namespace crowd {

namespace {

constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr uint32_t kFromStart = 0xFFFFFFFEu;

struct Entry {
    float cost;
    uint32_t lane;
};

bool before(const Entry& a, const Entry& b) { return a.cost < b.cost || (a.cost == b.cost && a.lane < b.lane); }

bool heap_push(Array<Entry>& heap, const Entry& e)
{
    if (!heap.push(e)) return false;
    uint32_t i = heap.size() - 1;
    while (i > 0) {
        const uint32_t parent = (i - 1) / 2;
        if (!before(e, heap[parent])) break;
        heap[i] = heap[parent];
        i = parent;
    }
    heap[i] = e;
    return true;
}

Entry heap_pop(Array<Entry>& heap)
{
    const Entry top = heap[0];
    const Entry last = heap.back();
    heap.pop();
    uint32_t i = 0;
    while (2 * i + 1 < heap.size()) {
        uint32_t child = 2 * i + 1;
        if (child + 1 < heap.size() && before(heap[child + 1], heap[child])) ++child;
        if (!before(heap[child], last)) break;
        heap[i] = heap[child];
        i = child;
    }
    if (heap.size()) heap[i] = last;
    return top;
}

}  // namespace

ages_result graph_find_path(const Graph& g, const Host& host, const ages_crowd_lane_ref& start,
                            const ages_crowd_lane_ref& goal, const ages_crowd_tag_filter* filter,
                            const uint8_t* closed, Array<uint32_t>& out)
{
    out.clear();
    if (start.lane == goal.lane && goal.distance >= start.distance)
        return out.push(start.lane) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;

    const uint32_t lanes = g.lanes.size();
    Array<float> cost;
    Array<uint32_t> previous;
    Array<Entry> heap;
    cost.init(host, AGES_MEM_TEMP);
    previous.init(host, AGES_MEM_TEMP);
    heap.init(host, AGES_MEM_TEMP);
    if (!cost.resize(lanes) || !previous.resize(lanes)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < lanes; ++i) {
        cost[i] = 3.4e38f;
        previous[i] = kNone;
    }

    // Costs are the distance walked to reach the start of a lane.
    auto relax = [&](uint32_t from, float from_cost, uint32_t parent) {
        const GraphLane& lane = g.lanes[from];
        for (uint32_t k = lane.links_begin; k < lane.links_end; ++k) {
            const ages_crowd_link& link = g.links[k];
            if (link.type != AGES_CROWD_LINK_OUTGOING && link.type != AGES_CROWD_LINK_ADJACENT) continue;
            if (filter && !tags_pass(*filter, g.lanes[link.lane].tags)) continue;
            if (closed && closed[link.lane]) continue;
            const float step = link.type == AGES_CROWD_LINK_ADJACENT ? lane.width : lane_length(g, from);
            const float next = from_cost + step;
            if (next < cost[link.lane]) {
                cost[link.lane] = next;
                previous[link.lane] = parent;
                if (!heap_push(heap, { next, link.lane })) return false;
            }
        }
        return true;
    };

    // A goal behind the start on the same lane is reached by coming round again,
    // so that lane is left open to be found a second time.
    if (start.lane == goal.lane) {
        if (!relax(start.lane, -start.distance, kFromStart)) return AGES_ERR_OUT_OF_MEMORY;
    } else {
        cost[start.lane] = -start.distance;
        if (!heap_push(heap, { -start.distance, start.lane })) return AGES_ERR_OUT_OF_MEMORY;
    }

    while (heap.size()) {
        const Entry e = heap_pop(heap);
        if (e.cost > cost[e.lane]) continue;  // stale
        if (e.lane == goal.lane) {
            uint32_t lane = goal.lane;
            for (uint32_t guard = 0; guard <= lanes; ++guard) {
                if (!out.push(lane)) return AGES_ERR_OUT_OF_MEMORY;
                const uint32_t parent = previous[lane];
                if (parent == kNone) break;
                if (parent == kFromStart) {
                    if (!out.push(start.lane)) return AGES_ERR_OUT_OF_MEMORY;
                    break;
                }
                lane = parent;
            }
            for (uint32_t i = 0; i < out.size() / 2; ++i) {
                const uint32_t t = out[i];
                out[i] = out[out.size() - 1 - i];
                out[out.size() - 1 - i] = t;
            }
            return AGES_OK;
        }
        if (!relax(e.lane, e.cost, e.lane)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_CROWD_ERR_NO_PATH;
}

}  // namespace crowd
}  // namespace ages
