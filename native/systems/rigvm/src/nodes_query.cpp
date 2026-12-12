// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// World trace queries as host data: the node writes a request and reads the
// host's answer to the same query id, normally last frame's.
#include "ages/animcore/transform.hpp"
#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

// The record's first query id plus the open loop slices, flattened.
uint32_t query_id(const Node& n)
{
    uint32_t index = 0;
    for (uint32_t i = 0; i < n.ex->slice_depth; ++i) {
        index = index * n.ex->slices[i].count + n.ex->slices[i].index;
    }
    if (index >= n.record->max_slices) {
        index = n.record->max_slices - 1;
        n.ex->warnings |= AGES_RIGVM_WARN_SLICE_CLAMPED;
    }
    return n.record->query_slot + index;
}

// operands: start, end, radius, mask, hit, position, normal, distance
void trace(const Node& n)
{
    using namespace ages::anim;
    Execution& ex = *n.ex;
    const uint32_t id = query_id(n);
    const Transform root = Transform::from(ex.root_to_world);

    uint32_t hit = 0;
    ages_vec3 position = n.get<ages_vec3>(1);
    ages_vec3 normal = {0.0f, 0.0f, 0.0f};
    float distance = 0.0f;
    for (uint32_t i = 0; i < ex.hit_count; ++i) {
        const ages_rigvm_trace_hit& h = ex.hits[i];
        if (h.query_id != id) continue;
        if (h.hit) {
            hit = 1;
            position = root.inverse_transform_position(h.position);
            normal = quat_inverse(root.q) * h.normal;  // a direction: unit length, no scale
            distance = h.distance;  // world units
        }
        break;
    }

    if (ex.request_count < ex.request_capacity) {
        ages_rigvm_trace_request r = {};
        r.query_id = id;
        r.mask = n.get<uint32_t>(3);
        r.start = root.transform_position(n.get<ages_vec3>(0));
        r.end = root.transform_position(n.get<ages_vec3>(1));
        r.radius = n.get<float>(2);
        ex.requests[ex.request_count++] = r;
    } else {
        ex.warnings |= AGES_RIGVM_WARN_REQUESTS_FULL;
    }

    n.set<uint32_t>(4, hit);
    n.set<ages_vec3>(5, position);
    n.set<ages_vec3>(6, normal);
    n.set<float>(7, distance);
}

const PinDef kTrace[] = {
    {"exec", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_INPUT, 0, {}},
    {"start", AGES_RIGVM_TYPE_VEC3, AGES_RIGVM_PIN_INPUT, 0, {}},
    {"end", AGES_RIGVM_TYPE_VEC3, AGES_RIGVM_PIN_INPUT, 0, {}},
    {"radius", AGES_RIGVM_TYPE_FLOAT, AGES_RIGVM_PIN_INPUT, 0, {}},
    {"mask", AGES_RIGVM_TYPE_INT, AGES_RIGVM_PIN_INPUT, 0, {0xffffffffu}},
    {"hit", AGES_RIGVM_TYPE_BOOL, AGES_RIGVM_PIN_OUTPUT, 0, {}},
    {"position", AGES_RIGVM_TYPE_VEC3, AGES_RIGVM_PIN_OUTPUT, 0, {}},
    {"normal", AGES_RIGVM_TYPE_VEC3, AGES_RIGVM_PIN_OUTPUT, 0, {}},
    {"distance", AGES_RIGVM_TYPE_FLOAT, AGES_RIGVM_PIN_OUTPUT, 0, {}},
    {"then", AGES_RIGVM_TYPE_EXEC, AGES_RIGVM_PIN_OUTPUT, 0, {}},
};

const NodeDef kNodes[] = {
    {"query.trace", "World", AGES_RIGVM_NODE_MUTABLE | AGES_RIGVM_NODE_QUERY, 0, kTrace,
     static_cast<uint32_t>(sizeof(kTrace) / sizeof(kTrace[0])), trace},
};

}  // namespace

NodeTable query_nodes() { return NodeTable{kNodes, 1}; }

}  // namespace rigvm
}  // namespace ages
