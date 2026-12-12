// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Structural validation of a graph blob. The blob is untrusted: nothing is read
// before its range has been checked. Problems of single nodes (unknown kind,
// settings values, wiring) are the compiler's business.
#include "ages/ages_pcg_nodes.h"
#include "src/internal.hpp"

namespace ages {
namespace pcg {

uint32_t attr_size(int32_t type)
{
    switch (type) {
    case AGES_PCG_ATTR_F32:
    case AGES_PCG_ATTR_I32:
    case AGES_PCG_ATTR_BOOL:
    case AGES_PCG_ATTR_NAME:
    case AGES_PCG_ATTR_STRING: return 4;
    case AGES_PCG_ATTR_F64:
    case AGES_PCG_ATTR_I64:
    case AGES_PCG_ATTR_ASSET: return 8;
    case AGES_PCG_ATTR_VEC2: return 16;
    case AGES_PCG_ATTR_VEC3:
    case AGES_PCG_ATTR_EULER: return 24;
    case AGES_PCG_ATTR_VEC4:
    case AGES_PCG_ATTR_QUAT: return 32;
    case AGES_PCG_ATTR_TRANSFORM: return 80;
    default: return 0;
    }
}

namespace {

constexpr uint32_t kMaxPins = 1u << 22;

bool string_ok(const ages_pcg_graph_header& h, uint32_t offset)
{
    return offset == AGES_PCG_NONE || offset < h.strings_size;
}

}  // namespace

ages_result blob_check(const uint8_t* blob, uint64_t size)
{
    if (!blob || size < sizeof(ages_pcg_graph_header) || size > (1ull << 30)) return AGES_ERR_CORRUPT_DATA;
    ages_pcg_graph_header h;
    memcpy(&h, blob, sizeof h);
    if (h.magic != AGES_PCG_GRAPH_MAGIC || h.version != AGES_PCG_GRAPH_VERSION || h.header_size != sizeof h ||
        h.total_size != size)
        return AGES_ERR_CORRUPT_DATA;
    if (h.node_count == 0 || h.node_count > AGES_PCG_MAX_GRAPH_NODES || h.pin_count > kMaxPins ||
        h.edge_count > kMaxPins || h.param_count > 65535 || h.radius_count > 1024 || h.settings_size > size ||
        h.strings_size > size)
        return AGES_ERR_CORRUPT_DATA;

    // Sections follow each other, each on an 8-byte boundary.
    uint64_t at = sizeof h;
    const uint64_t sizes[7] = {uint64_t(h.node_count) * sizeof(ages_pcg_node_def),
                               uint64_t(h.pin_count) * sizeof(ages_pcg_pin_def),
                               uint64_t(h.edge_count) * sizeof(ages_pcg_edge_def),
                               uint64_t(h.param_count) * sizeof(ages_pcg_param_def),
                               uint64_t(h.radius_count) * sizeof(ages_pcg_grid_radius),
                               h.settings_size,
                               h.strings_size};
    uint64_t starts[7];
    for (int i = 0; i < 7; ++i) {
        at = (at + 7) & ~uint64_t(7);
        starts[i] = at;
        if (at > size || sizes[i] > size - at) return AGES_ERR_CORRUPT_DATA;
        at += sizes[i];
    }
    if (at != size) return AGES_ERR_CORRUPT_DATA;
    // Zero-sized strings are fine; otherwise the section ends with a NUL, so every
    // offset inside it is a terminated string.
    if (h.strings_size && blob[size - 1] != 0) return AGES_ERR_CORRUPT_DATA;
    if (!string_ok(h, h.name)) return AGES_ERR_CORRUPT_DATA;

    const auto* nodes = reinterpret_cast<const ages_pcg_node_def*>(blob + starts[0]);
    const auto* pins = reinterpret_cast<const ages_pcg_pin_def*>(blob + starts[1]);
    const auto* edges = reinterpret_cast<const ages_pcg_edge_def*>(blob + starts[2]);
    const auto* params = reinterpret_cast<const ages_pcg_param_def*>(blob + starts[3]);
    const auto* radii = reinterpret_cast<const ages_pcg_grid_radius*>(blob + starts[4]);

    uint64_t pins_owned = 0;
    for (uint32_t i = 0; i < h.node_count; ++i) {
        const ages_pcg_node_def& n = nodes[i];
        if (n.pin_begin > h.pin_count || n.pin_count > h.pin_count - n.pin_begin) return AGES_ERR_CORRUPT_DATA;
        if ((n.settings_offset & 7) || n.settings_offset > h.settings_size ||
            n.settings_size > h.settings_size - n.settings_offset || !string_ok(h, n.title))
            return AGES_ERR_CORRUPT_DATA;
        pins_owned += n.pin_count;
    }
    if (pins_owned != h.pin_count) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t i = 0; i < h.pin_count; ++i) {
        const ages_pcg_pin_def& p = pins[i];
        if (p.node >= h.node_count) return AGES_ERR_CORRUPT_DATA;
        const ages_pcg_node_def& n = nodes[p.node];
        if (i < n.pin_begin || i >= n.pin_begin + n.pin_count) return AGES_ERR_CORRUPT_DATA;
        if (p.direction != AGES_PCG_PIN_IN && p.direction != AGES_PCG_PIN_OUT) return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h.edge_count; ++i) {
        const ages_pcg_edge_def& e = edges[i];
        if (e.from_pin >= h.pin_count || e.to_pin >= h.pin_count) return AGES_ERR_CORRUPT_DATA;
        if (pins[e.from_pin].direction != AGES_PCG_PIN_OUT || pins[e.to_pin].direction != AGES_PCG_PIN_IN)
            return AGES_ERR_CORRUPT_DATA;
    }
    for (uint32_t i = 0; i < h.param_count; ++i) {
        const ages_pcg_param_def& p = params[i];
        const uint32_t bytes = attr_size(p.type);
        if (!bytes || (p.default_offset & 7) || p.default_offset > h.settings_size ||
            bytes > h.settings_size - p.default_offset)
            return AGES_ERR_CORRUPT_DATA;
        if (p.type == AGES_PCG_ATTR_STRING) {
            uint32_t offset;
            memcpy(&offset, blob + starts[5] + p.default_offset, 4);
            if (!string_ok(h, offset)) return AGES_ERR_CORRUPT_DATA;
        }
    }
    for (uint32_t i = 0; i < h.radius_count; ++i) {
        const ages_pcg_grid_radius& r = radii[i];
        if (!(r.generation_radius >= 0.0) || !(r.cleanup_radius >= r.generation_radius) ||
            !__builtin_isfinite(r.cleanup_radius))
            return AGES_ERR_CORRUPT_DATA;
    }
    if (h.input_node >= h.node_count || h.output_node >= h.node_count ||
        nodes[h.input_node].kind != AGES_PCG_NODE_INPUT || nodes[h.output_node].kind != AGES_PCG_NODE_OUTPUT)
        return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

}  // namespace pcg
}  // namespace ages
