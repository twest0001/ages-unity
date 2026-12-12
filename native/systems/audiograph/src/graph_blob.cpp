// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/graph_blob.hpp"

#include <string.h>

#include "ages/core/hash_map.hpp"
#include "epic/graph/variable_ops.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

constexpr uint32_t kMaxBindings = 1u << 22;
constexpr uint32_t kMaxLiterals = 1u << 20;
constexpr uint32_t kMaxLiteralBytes = 1u << 27;
constexpr uint32_t kMaxOrders = 1u << 20;
constexpr uint32_t kMaxStringBytes = 1u << 24;
constexpr uint32_t kMaxVariables = 65535u;

struct Check {
    const Host& host;
    const CatalogIndex& catalog;
    GraphView v{};

    ages_result fail(ages_result code, const char* what, uint32_t index)
    {
        host.logf(AGES_LOG_ERROR, "audiograph", "graph blob: %s (index %u)", what, index);
        return code;
    }
    ages_result bad(const char* what, uint32_t index = 0) { return fail(AGES_ERR_CORRUPT_DATA, what, index); }

    bool string_ok(uint32_t at) const { return at < v.header->string_bytes; }

    ages_result sections(const uint8_t* data, uint64_t size)
    {
        if (size < sizeof(ages_ag_graph_header)) return bad("smaller than the header");
        const ages_ag_graph_header* h = reinterpret_cast<const ages_ag_graph_header*>(data);
        v.header = h;
        if (h->magic != AGES_AG_GRAPH_MAGIC) return bad("bad magic");
        if (h->version != AGES_AG_GRAPH_VERSION) return fail(AGES_ERR_VERSION, "unsupported blob version", h->version);
        if (h->header_size != sizeof(ages_ag_graph_header) || h->flags) return bad("bad header size or flags");
        if (h->total_size != size) return bad("size does not match the header");
        if (h->node_count > AGES_AG_MAX_NODES || h->input_count > AGES_AG_MAX_GRAPH_VERTICES ||
            h->output_count > AGES_AG_MAX_GRAPH_VERTICES || h->binding_count > kMaxBindings ||
            h->literal_count > kMaxLiterals || h->literal_bytes > kMaxLiteralBytes || h->order_count > kMaxOrders ||
            h->variable_count > kMaxVariables || h->string_bytes < 1 || h->string_bytes > kMaxStringBytes)
            return bad("a count is over its limit");

        uint64_t at = sizeof(ages_ag_graph_header);
        bool ok = true;
        const auto take = [&](uint64_t bytes) -> const uint8_t* {
            const uint64_t start = (at + 7) & ~(uint64_t)7;
            if (start > size || bytes > size - start) {
                ok = false;
                return data;
            }
            for (uint64_t i = at; i < start; ++i)
                if (data[i]) ok = false;
            at = start + bytes;
            return data + start;
        };
        v.nodes = reinterpret_cast<const ages_ag_node_def*>(take((uint64_t)h->node_count * sizeof(ages_ag_node_def)));
        v.bindings = reinterpret_cast<const ages_ag_binding_def*>(
            take((uint64_t)h->binding_count * sizeof(ages_ag_binding_def)));
        v.inputs = reinterpret_cast<const ages_ag_input_def*>(take((uint64_t)h->input_count * sizeof(ages_ag_input_def)));
        v.outputs = reinterpret_cast<const ages_ag_output_def*>(
            take((uint64_t)h->output_count * sizeof(ages_ag_output_def)));
        v.literals = reinterpret_cast<const ages_ag_literal_def*>(
            take((uint64_t)h->literal_count * sizeof(ages_ag_literal_def)));
        v.literal_data = take(h->literal_bytes);
        v.orders = reinterpret_cast<const ages_ag_order_def*>(take((uint64_t)h->order_count * sizeof(ages_ag_order_def)));
        v.variables = reinterpret_cast<const ages_ag_variable_def*>(
            take((uint64_t)h->variable_count * sizeof(ages_ag_variable_def)));
        v.strings = reinterpret_cast<const char*>(take(h->string_bytes));
        if (!ok || at != size) return bad("sections do not fill the blob");
        if (graph_content_hash(data + sizeof *h, size - sizeof *h) != h->content_hash) return bad("content hash");
        if (v.strings[0] || v.strings[h->string_bytes - 1]) return bad("string table is not terminated");
        return AGES_OK;
    }

    ages_result literals()
    {
        for (uint32_t i = 0; i < v.header->literal_count; ++i) {
            const ages_ag_literal_def& l = v.literals[i];
            if (type_is_array(l.type)) {
                const uint32_t size = array_element_size(type_element(l.type));
                if (!size || l.type != (type_element(l.type) | AGES_AG_TYPE_ARRAY)) return bad("literal type", i);
                if (l.count > AGES_AG_MAX_ARRAY || l.bits % size ||
                    l.bits > v.header->literal_bytes || (uint64_t)l.count * size > v.header->literal_bytes - l.bits)
                    return bad("array literal range", i);
                continue;
            }
            if (!type_valid(l.type) || l.type == AGES_AG_TYPE_AUDIO) return bad("literal type", i);
            if (l.count != 1) return bad("scalar literal count", i);
            if ((l.type == AGES_AG_TYPE_BOOL || l.type == AGES_AG_TYPE_TRIGGER) && l.bits > 1)
                return bad("bool or trigger literal", i);
            if (l.type == AGES_AG_TYPE_STRING && l.bits >= v.header->string_bytes) return bad("string literal", i);
        }
        return AGES_OK;
    }

    bool enum_ok(int32_t type, uint32_t enum_id) const
    {
        return type_element(type) == AGES_AG_TYPE_ENUM ? catalog_find_enum(enum_id) != nullptr : true;
    }

    // A literal usable as a value of `type` in a slot of `capacity` elements.
    bool literal_fits(uint32_t index, int32_t type, uint32_t capacity) const
    {
        if (index >= v.header->literal_count || v.literals[index].type != type) return false;
        return !type_is_array(type) || v.literals[index].count <= capacity;
    }

    ages_result inputs_outputs()
    {
        HashMap64 names(host), roles(host);
        for (uint32_t i = 0; i < v.header->input_count; ++i) {
            const ages_ag_input_def& d = v.inputs[i];
            if (!string_ok(d.name_str) || d.name_id != ages_name_id(v.strings + d.name_str)) return bad("input name", i);
            if (names.find(d.name_id, nullptr)) return bad("duplicate input name", i);
            if (!names.set(d.name_id, i)) return AGES_ERR_OUT_OF_MEMORY;
            if (!type_valid(d.type) || d.type == AGES_AG_TYPE_AUDIO) return bad("input type", i);
            if (!enum_ok(d.type, d.enum_id)) return bad("input enum id", i);
            if (d.flags & ~(AGES_AG_VERTEX_CONSTRUCTOR | AGES_AG_VERTEX_PRIVATE)) return bad("input flags", i);
            if (d.type == AGES_AG_TYPE_STRING && !(d.flags & AGES_AG_VERTEX_CONSTRUCTOR))
                return bad("a string input must be a constructor input", i);
            if (d.array_capacity > AGES_AG_MAX_ARRAY || (d.array_capacity && !type_is_array(d.type)))
                return bad("input array capacity", i);
            if (d.default_literal != AGES_AG_NONE && !literal_fits(d.default_literal, d.type, d.array_capacity))
                return bad("input default literal", i);
            if (d.role != AGES_AG_ROLE_NONE) {
                const bool ok = (d.role == AGES_AG_ROLE_PLAY && d.type == AGES_AG_TYPE_TRIGGER) ||
                                ((d.role == AGES_AG_ROLE_AZIMUTH || d.role == AGES_AG_ROLE_ELEVATION ||
                                  d.role == AGES_AG_ROLE_DISTANCE) && d.type == AGES_AG_TYPE_FLOAT);
                if (!ok || roles.find(d.role, nullptr)) return bad("input role", i);
                if (!roles.set(d.role, i)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        names.clear();
        roles.clear();
        uint32_t channel_mask = 0;
        for (uint32_t i = 0; i < v.header->output_count; ++i) {
            const ages_ag_output_def& d = v.outputs[i];
            if (!string_ok(d.name_str) || d.name_id != ages_name_id(v.strings + d.name_str))
                return bad("output name", i);
            if (names.find(d.name_id, nullptr)) return bad("duplicate output name", i);
            if (!names.set(d.name_id, i)) return AGES_ERR_OUT_OF_MEMORY;
            if (!type_valid(d.type) || d.type == AGES_AG_TYPE_STRING) return bad("output type", i);
            if (d.flags & ~AGES_AG_VERTEX_WATCH) return bad("output flags", i);
            if ((d.flags & AGES_AG_VERTEX_WATCH) &&
                (type_is_array(d.type) || d.type == AGES_AG_TYPE_AUDIO || d.type == AGES_AG_TYPE_TRIGGER))
                return bad("only scalar outputs can be watched", i);
            if (d.role != AGES_AG_ROLE_NONE) {
                if (roles.find(d.role, nullptr)) return bad("duplicate output role", i);
                if (!roles.set(d.role, i)) return AGES_ERR_OUT_OF_MEMORY;
                if (d.role >= AGES_AG_ROLE_CHANNEL0 && d.role < AGES_AG_ROLE_CHANNEL0 + AGES_AG_MAX_CHANNELS) {
                    if (d.type != AGES_AG_TYPE_AUDIO) return bad("a channel output must be audio", i);
                    channel_mask |= 1u << (d.role - AGES_AG_ROLE_CHANNEL0);
                } else if (d.role != AGES_AG_ROLE_FINISHED || d.type != AGES_AG_TYPE_TRIGGER) {
                    return bad("output role", i);
                }
            }
        }
        static const uint32_t kLayoutChannels[6] = {0, 1, 2, 4, 6, 8};
        if (v.header->layout > AGES_AG_LAYOUT_SURROUND_71 || v.header->channels != kLayoutChannels[v.header->layout] ||
            channel_mask != (1u << v.header->channels) - 1u)
            return bad("layout, channels and channel roles do not match");
        return AGES_OK;
    }

    ages_result variables()
    {
        for (uint32_t i = 0; i < v.header->variable_count; ++i) {
            const ages_ag_variable_def& d = v.variables[i];
            bool ok = false;
            if (type_is_array(d.type)) {
                const int32_t e = type_element(d.type);
                ok = e == AGES_AG_TYPE_FLOAT || e == AGES_AG_TYPE_INT32 || e == AGES_AG_TYPE_BOOL ||
                     e == AGES_AG_TYPE_TIME;
            } else {
                ok = d.type == AGES_AG_TYPE_FLOAT || d.type == AGES_AG_TYPE_INT32 || d.type == AGES_AG_TYPE_BOOL ||
                     d.type == AGES_AG_TYPE_TIME || d.type == AGES_AG_TYPE_TRIGGER || d.type == AGES_AG_TYPE_AUDIO;
            }
            if (!ok) return bad("variable type", i);
            if (d.array_capacity > AGES_AG_MAX_ARRAY || (d.array_capacity && !type_is_array(d.type)))
                return bad("variable array capacity", i);
            if (d.default_literal != AGES_AG_NONE && !literal_fits(d.default_literal, d.type, d.array_capacity))
                return bad("variable default literal", i);
        }
        return AGES_OK;
    }

    // The source of an input or graph output of `type`.
    // `enum_id` 0 accepts any enum (graph outputs do not name one).
    bool source_ok(const ages_ag_binding_def& b, int32_t type, uint32_t enum_id) const
    {
        const bool is_enum = type_element(type) == AGES_AG_TYPE_ENUM && enum_id != 0;
        switch (b.kind) {
        case AGES_AG_BIND_EDGE: {
            if (b.a >= v.header->node_count) return false;
            const OpDesc* src = catalog.find(v.nodes[b.a].op_kind);
            if (!src || b.b >= src->output_count) return false;
            return src->outputs[b.b].type == type && (!is_enum || src->outputs[b.b].enum_id == enum_id);
        }
        case AGES_AG_BIND_LITERAL: return literal_fits(b.a, type, AGES_AG_MAX_ARRAY);
        case AGES_AG_BIND_INPUT:
            return b.a < v.header->input_count && v.inputs[b.a].type == type &&
                   (!is_enum || v.inputs[b.a].enum_id == enum_id);
        default: return false;
        }
    }

    ages_result nodes()
    {
        const uint32_t n = v.header->node_count;
        HashMap64 uids(host);
        for (uint32_t i = 0; i < n; ++i) { // ops first: edges look at their source's op
            const ages_ag_node_def& d = v.nodes[i];
            const OpDesc* op = catalog.find(d.op_kind);
            if (!op) return fail(AGES_ERR_VERSION, "unknown op kind", i);
            if (d.op_version > op->op_version) return fail(AGES_ERR_VERSION, "op version is newer than the library", i);
            if (!d.op_version) return bad("op version 0", i);
        }
        for (uint32_t i = 0; i < n; ++i) {
            const ages_ag_node_def& d = v.nodes[i];
            const OpDesc* op = catalog.find(d.op_kind);
            if (!d.uid || uids.find(d.uid, nullptr)) return bad("node uid is 0 or repeated", i);
            if (!uids.set(d.uid, i)) return AGES_ERR_OUT_OF_MEMORY;
            if (!string_ok(d.name_str)) return bad("node name", i);
            if (d.config_literal != AGES_AG_NONE && d.config_literal >= v.header->literal_count)
                return bad("config literal", i);
            if (d.binding_begin > v.header->binding_count || d.binding_count > v.header->binding_count - d.binding_begin ||
                d.binding_count > op->input_count)
                return bad("node bindings", i);
            for (uint32_t k = 0; k < d.binding_count; ++k) {
                const ages_ag_binding_def& b = v.bindings[d.binding_begin + k];
                const OpVertex& in = op->inputs[k];
                if (b.kind == AGES_AG_BIND_DEFAULT) continue;
                if (!source_ok(b, in.type, in.enum_id)) return bad("binding source or type", i);
                if (in.flags & AGES_AG_VERTEX_CONSTRUCTOR) {
                    if (b.kind == AGES_AG_BIND_EDGE ||
                        (b.kind == AGES_AG_BIND_INPUT && !(v.inputs[b.a].flags & AGES_AG_VERTEX_CONSTRUCTOR)))
                        return bad("a constructor input needs a literal or constructor graph input", i);
                }
            }
            int32_t var_type = 0;
            if (variable_op_role(*op, &var_type) != kVarNone) {
                if (d.config_literal == AGES_AG_NONE) return bad("variable node without a variable", i);
                const ages_ag_literal_def& l = v.literals[d.config_literal];
                if (l.type != AGES_AG_TYPE_INT32 || (uint32_t)l.bits >= v.header->variable_count ||
                    v.variables[(uint32_t)l.bits].type != var_type)
                    return bad("variable node index or type", i);
            }
        }
        for (uint32_t i = 0; i < v.header->output_count; ++i)
            if (!source_ok(v.outputs[i].source, v.outputs[i].type, 0)) return bad("graph output source or type", i);
        for (uint32_t i = 0; i < v.header->order_count; ++i)
            if (v.orders[i].before >= n || v.orders[i].after >= n || v.orders[i].before == v.orders[i].after)
                return bad("order edge", i);
        return AGES_OK;
    }
};

} // namespace

uint64_t graph_content_hash(const void* data, uint64_t size)
{
    uint64_t h = 14695981039346656037ull;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

ages_result graph_validate(const Host& host, const CatalogIndex& catalog, const uint8_t* data, uint64_t size,
                           GraphView* out)
{
    Check c{host, catalog};
    ages_result r = c.sections(data, size);
    if (r == AGES_OK) r = c.literals();
    if (r == AGES_OK) r = c.inputs_outputs();
    if (r == AGES_OK) r = c.variables();
    if (r == AGES_OK) r = c.nodes();
    if (r == AGES_OK) *out = c.v;
    return r;
}

} // namespace ag
} // namespace ages
