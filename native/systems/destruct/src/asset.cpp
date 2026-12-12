// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "asset.hpp"

#include <string.h>

#include "ages/core/blob.hpp"

namespace ages::destruct {

namespace {

bool finite(float v) { return __builtin_isfinite(v); }
bool finite3(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); } // AGES-AXIS-OK: validation
bool non_negative(float v) { return finite(v) && v >= 0.0f; }

uint64_t fnv64(const uint8_t* data, uint64_t size)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ data[i]) * 1099511628211ull;
    return h;
}

// [offset, offset + count * stride) lies in the blob, 8-aligned, at or after *end.
bool section(uint64_t offset, uint64_t count, uint64_t stride, uint64_t total, uint64_t* end)
{
    if ((offset & 7u) || offset < *end || offset > total) return false;
    if (count > (total - offset) / stride) return false;
    *end = offset + count * stride;
    return true;
}

bool settings_valid(const ages_destruct_cook_desc& s)
{
    if (s.size != sizeof(ages_destruct_cook_desc) || s.version != AGES_DESTRUCT_COOK_DESC_VERSION) return false;
    if (s.damage_model != AGES_DESTRUCT_DAMAGE_THRESHOLD && s.damage_model != AGES_DESTRUCT_DAMAGE_STRENGTH) return false;
    if (s.threshold_count < 1 || s.threshold_count > AGES_DESTRUCT_THRESHOLD_LEVELS) return false;
    for (uint32_t i = 0; i < AGES_DESTRUCT_THRESHOLD_LEVELS; ++i)
        if (!non_negative(s.thresholds[i])) return false;
    if (!non_negative(s.break_factor) || !non_negative(s.shock_factor) || !non_negative(s.tensile_strength)) return false;
    if (!non_negative(s.density) || !non_negative(s.slow_speed)) return false;
    if (!non_negative(s.crack_ratio) || !(s.crack_ratio < 1.0f)) return false;
    for (int i = 0; i < 2; ++i)
        if (!non_negative(s.sleep_time[i]) || !non_negative(s.break_time[i]) || !non_negative(s.removal_duration[i]))
            return false;
    return true;
}

bool nodes_valid(const ages_destruct_node* nodes, uint32_t count, uint32_t hull_count, uint32_t* leaf_count,
                 uint32_t* level_count)
{
    *leaf_count = 0;
    *level_count = 0;
    // Each node but the root must be claimed by exactly one parent's child range.
    // Breadth-first order makes the ranges consecutive.
    uint32_t next_child = 1;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_destruct_node& n = nodes[i];
        if (i == 0) {
            if (n.parent != AGES_DESTRUCT_INDEX_NONE || n.level != 0) return false;
        } else {
            if (n.parent >= i) return false;
            const ages_destruct_node& p = nodes[n.parent];
            if (i < p.first_child || i - p.first_child >= p.child_count) return false;
            if (n.level != p.level + 1) return false;
        }
        if (n.level >= AGES_DESTRUCT_MAX_LEVELS) return false;
        if (n.level + 1 > *level_count) *level_count = n.level + 1;
        const bool leaf = (n.flags & AGES_DESTRUCT_NODE_LEAF) != 0;
        if (leaf != (n.child_count == 0)) return false;
        if (leaf) ++*leaf_count;
        if (n.child_count) {
            if (n.first_child != next_child || n.child_count > count - next_child) return false;
            next_child += n.child_count;
        }
        if (n.hull_point_count > AGES_DESTRUCT_MAX_HULL_POINTS || n.hull_first_point > hull_count ||
            n.hull_point_count > hull_count - n.hull_first_point)
            return false;
        const ages_quat q = n.rest.rot;
        if (!finite3(n.rest.pos) || !finite3(n.rest.scale) || !finite(q.x) || !finite(q.y) || !finite(q.z) || !finite(q.w)) // AGES-AXIS-OK: validation
            return false;
        if (!finite3(n.bounds_min) || !finite3(n.bounds_max) || !finite3(n.inertia)) return false;
        if (!non_negative(n.volume) || !non_negative(n.mass) || !non_negative(n.diameter)) return false;
    }
    return next_child == count;
}

bool edges_valid(const ages_destruct_edge* edges, uint32_t edge_count, const ages_destruct_node* nodes, uint32_t node_count)
{
    for (uint32_t i = 0; i < edge_count; ++i) {
        const ages_destruct_edge& e = edges[i];
        if (e.node_a >= e.node_b || e.node_b >= node_count || !non_negative(e.area)) return false;
        if (nodes[e.node_a].parent != nodes[e.node_b].parent) return false;
        if (i) {
            const ages_destruct_edge& p = edges[i - 1];
            if (p.node_a > e.node_a || (p.node_a == e.node_a && p.node_b >= e.node_b)) return false;
        }
    }
    return true;
}

} // namespace

ages_result load_asset(Host host, const void* blob, uint64_t blob_size, AssetData* out)
{
    if (!blob || !out) return AGES_ERR_INVALID_ARG;
    if (blob_size < sizeof(ages_destruct_asset_header) || blob_size > (1ull << 30)) return AGES_ERR_CORRUPT_DATA;
    ages_destruct_asset_header h;
    memcpy(&h, blob, sizeof(h)); // the caller's pointer may be unaligned
    if (h.magic != AGES_DESTRUCT_ASSET_MAGIC) return AGES_ERR_CORRUPT_DATA;
    if (h.version != AGES_DESTRUCT_ASSET_VERSION) return AGES_ERR_VERSION;
    if (h.total_size != blob_size || (h.flags & ~AGES_DESTRUCT_ASSET_HAS_PARTS)) return AGES_ERR_CORRUPT_DATA;
    if (h.node_count < 1 || h.node_count > AGES_DESTRUCT_MAX_NODES) return AGES_ERR_CORRUPT_DATA;

    uint64_t end = sizeof(h);
    if (!section(h.settings_offset, 1, sizeof(ages_destruct_cook_desc), blob_size, &end) ||
        !section(h.nodes_offset, h.node_count, sizeof(ages_destruct_node), blob_size, &end) ||
        !section(h.edges_offset, h.edge_count, sizeof(ages_destruct_edge), blob_size, &end) ||
        !section(h.hull_offset, h.hull_point_count, sizeof(ages_vec3), blob_size, &end))
        return AGES_ERR_CORRUPT_DATA;
    // The parts section's size is known only from the nodes; check its start here.
    const uint64_t parts_offset = (end + 7) & ~uint64_t(7);
    if ((h.flags & AGES_DESTRUCT_ASSET_HAS_PARTS) && parts_offset > blob_size) return AGES_ERR_CORRUPT_DATA;

    const uint8_t* bytes = static_cast<const uint8_t*>(blob);
    const uint8_t* body = bytes + sizeof(h);
    const uint64_t body_size = blob_size - sizeof(h);
    if (crc32(body, body_size) != h.crc32 || fnv64(body, body_size) != h.content_hash) return AGES_ERR_CORRUPT_DATA;

    out->storage.init(host, AGES_MEM_ASSET);
    const uint64_t words = (blob_size + 7) / 8;
    if (!out->storage.resize(uint32_t(words))) return AGES_ERR_OUT_OF_MEMORY;
    uint8_t* copy = reinterpret_cast<uint8_t*>(out->storage.data());
    memcpy(copy, blob, blob_size);

    epic::Asset& v = out->view;
    v.settings = reinterpret_cast<const ages_destruct_cook_desc*>(copy + h.settings_offset);
    v.nodes = reinterpret_cast<const ages_destruct_node*>(copy + h.nodes_offset);
    v.edges = reinterpret_cast<const ages_destruct_edge*>(copy + h.edges_offset);
    v.hull_points = reinterpret_cast<const ages_vec3*>(copy + h.hull_offset);
    v.node_count = h.node_count;
    v.edge_count = h.edge_count;

    // Validate the copy, never the caller's buffer.
    if (!settings_valid(*v.settings) ||
        !nodes_valid(v.nodes, v.node_count, h.hull_point_count, &out->leaf_count, &out->level_count) ||
        !edges_valid(v.edges, v.edge_count, v.nodes, v.node_count))
        return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.hull_point_count; ++i)
        if (!finite3(v.hull_points[i])) return AGES_ERR_CORRUPT_DATA;

    // Convex parts of concave leaves.
    uint64_t part_total = 0;
    for (uint32_t i = 0; i < v.node_count; ++i) {
        const uint32_t parts = v.nodes[i].hull_part_count;
        if (parts > AGES_DESTRUCT_MAX_HULL_PARTS) return AGES_ERR_CORRUPT_DATA;
        if (parts >= 2) part_total += parts;
    }
    if (!(h.flags & AGES_DESTRUCT_ASSET_HAS_PARTS)) {
        if (part_total || ((end + 7) & ~uint64_t(7)) != blob_size) return AGES_ERR_CORRUPT_DATA;
    } else {
        if (!part_total || parts_offset + part_total * sizeof(uint32_t) > blob_size ||
            ((parts_offset + part_total * sizeof(uint32_t) + 7) & ~uint64_t(7)) != blob_size)
            return AGES_ERR_CORRUPT_DATA;
        out->part_counts = reinterpret_cast<const uint32_t*>(copy + parts_offset);
        out->part_first.init(host, AGES_MEM_ASSET);
        if (!out->part_first.resize(v.node_count)) return AGES_ERR_OUT_OF_MEMORY;
        uint32_t next = 0;
        for (uint32_t i = 0; i < v.node_count; ++i) {
            const ages_destruct_node& n = v.nodes[i];
            if (n.hull_part_count < 2) continue;
            out->part_first[i] = next;
            uint64_t sum = 0;
            for (uint32_t k = 0; k < n.hull_part_count; ++k) {
                const uint32_t c = out->part_counts[next + k];
                if (c < 4) return AGES_ERR_CORRUPT_DATA;
                sum += c;
            }
            if (sum != n.hull_point_count) return AGES_ERR_CORRUPT_DATA;
            next += n.hull_part_count;
        }
    }

    if (!finite(h.meters_per_unit) || !(h.meters_per_unit > 0.0f)) return AGES_ERR_CORRUPT_DATA;
    const float host_mpu = host.space().meters_per_unit;
    if (__builtin_fabsf(h.meters_per_unit - host_mpu) > 1e-6f * host_mpu) return AGES_ERR_UNSUPPORTED;

    out->hull_point_count = h.hull_point_count;
    out->meters_per_unit = h.meters_per_unit;
    out->content_hash = h.content_hash;
    return AGES_OK;
}

void fill_asset_info(const AssetData& asset, ages_destruct_asset_info* out)
{
    const ages_destruct_node& root = asset.view.nodes[0];
    *out = ages_destruct_asset_info{};
    out->size = sizeof(ages_destruct_asset_info);
    out->version = AGES_DESTRUCT_ASSET_INFO_VERSION;
    out->node_count = asset.view.node_count;
    out->leaf_count = asset.leaf_count;
    out->level_count = asset.level_count;
    out->edge_count = asset.view.edge_count;
    out->hull_point_count = asset.hull_point_count;
    out->bounds_min = root.bounds_min;
    out->total_mass = root.mass;
    out->bounds_max = root.bounds_max;
    out->meters_per_unit = asset.meters_per_unit;
    out->content_hash = asset.content_hash;
}

} // namespace ages::destruct
