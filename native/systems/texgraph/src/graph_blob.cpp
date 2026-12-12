// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Graph blob validation. The blob is untrusted: every size, index, offset and
// enum is checked before anything reads through it.
#include <stdio.h>

#include "tg_internal.hpp"

namespace ages {
namespace tg {

void Diagnostics::add(uint64_t node_uid, ages_result code, uint32_t pin, const char* message)
{
    if (first_error == AGES_OK) first_error = code;
    if (out && count < capacity) {
        ages_tg_diagnostic& d = out[count];
        memset(static_cast<void*>(&d), 0, sizeof(d));
        d.node_uid = node_uid;
        d.code = code;
        d.severity = AGES_TG_SEVERITY_ERROR;
        d.pin = pin;
        snprintf(d.message, sizeof(d.message), "%s", message);
    }
    ++count;
}

void free_graph(const Host& host, Graph* g)
{
    if (!g) return;
    host.free(g->order);
    host.free(g->storage);
    host.free(g);
}

namespace {

uint64_t fnv64(const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t pad8(uint64_t n) { return (n + 7u) & ~uint64_t(7); }
bool finite4(const float* v)
{
    return __builtin_isfinite(v[0]) && __builtin_isfinite(v[1]) && __builtin_isfinite(v[2]) && __builtin_isfinite(v[3]);
}
bool valid_format(int32_t f) { return f >= AGES_TG_FORMAT_AUTO && f <= AGES_TG_FORMAT_RGBA32F; }
bool valid_log2(int32_t v) { return v >= AGES_TG_MIN_SIZE_LOG2 && v <= AGES_TG_MAX_SIZE_LOG2; }

// Whether a value of type `value` may feed a pin of type `pin`.
bool value_fits(int32_t pin, int32_t value)
{
    if (pin == AGES_TG_TYPE_IMAGE) return numeric_type(value) && value != AGES_TG_TYPE_ENUM;
    const bool pin_vec4 = pin == AGES_TG_TYPE_FLOAT4 || pin == AGES_TG_TYPE_COLOR;
    const bool value_vec4 = value == AGES_TG_TYPE_FLOAT4 || value == AGES_TG_TYPE_COLOR;
    return pin == value || (pin_vec4 && value_vec4);
}

// Sections and strings. Fills the pointers of `g`; false = not a usable blob.
bool map_sections(Graph* g, uint64_t size, Diagnostics* diags)
{
    const uint8_t* base = reinterpret_cast<const uint8_t*>(g->storage);
    const ages_tg_graph_header& h = *reinterpret_cast<const ages_tg_graph_header*>(base);
    g->header = &h;
    if (h.magic != AGES_TG_GRAPH_MAGIC) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "not a texture graph blob");
        return false;
    }
    if (h.version != AGES_TG_GRAPH_VERSION || h.header_size != sizeof(h)) {
        diags->add(0, AGES_ERR_VERSION, AGES_TG_NONE, "unsupported graph version");
        return false;
    }
    // Every count is bounded before it is multiplied.
    if (h.total_size != size || h.node_count > AGES_TG_MAX_NODES ||
        h.binding_count > AGES_TG_MAX_NODES * (AGES_TG_MAX_OP_INPUTS + AGES_TG_MAX_OP_PARAMS) ||
        h.param_count > AGES_TG_MAX_PARAMS || h.output_count > AGES_TG_MAX_OUTPUTS ||
        h.literal_count > h.binding_count + h.param_count || h.data_bytes > size || h.string_bytes > size) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad counts or size");
        return false;
    }
    uint64_t at = sizeof(h);
    const auto section = [&](uint64_t bytes) {
        const uint64_t start = at;
        at += pad8(bytes);
        return start;
    };
    const uint64_t nodes = section(uint64_t(h.node_count) * sizeof(ages_tg_node_def));
    const uint64_t bindings = section(uint64_t(h.binding_count) * sizeof(ages_tg_binding_def));
    const uint64_t params = section(uint64_t(h.param_count) * sizeof(ages_tg_param_def));
    const uint64_t outputs = section(uint64_t(h.output_count) * sizeof(ages_tg_output_def));
    const uint64_t literals = section(uint64_t(h.literal_count) * sizeof(ages_tg_literal_def));
    const uint64_t data = section(h.data_bytes);
    const uint64_t strings = section(h.string_bytes);
    if (at != size) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "section sizes do not add up");
        return false;
    }
    if (fnv64(base + h.header_size, size - h.header_size) != h.content_hash) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "content hash mismatch");
        return false;
    }
    g->nodes = reinterpret_cast<const ages_tg_node_def*>(base + nodes);
    g->bindings = reinterpret_cast<const ages_tg_binding_def*>(base + bindings);
    g->params = reinterpret_cast<const ages_tg_param_def*>(base + params);
    g->outputs = reinterpret_cast<const ages_tg_output_def*>(base + outputs);
    g->literals = reinterpret_cast<const ages_tg_literal_def*>(base + literals);
    g->data = base + data;
    g->strings = reinterpret_cast<const char*>(base + strings);
    if (h.string_bytes == 0 || g->strings[0] != 0 || g->strings[h.string_bytes - 1] != 0) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad string table");
        return false;
    }
    if (!valid_format(h.default_format) || !valid_log2(h.default_log2_width) || !valid_log2(h.default_log2_height)) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad default size or format");
        return false;
    }
    return true;
}

void check_literals(const Graph& g, Diagnostics* diags)
{
    const ages_tg_graph_header& h = *g.header;
    for (uint32_t i = 0; i < h.literal_count; ++i) {
        const ages_tg_literal_def& l = g.literals[i];
        bool ok = true;
        if (numeric_type(l.type)) {
            ok = finite4(l.value);
        } else if (l.type == AGES_TG_TYPE_IMAGE_REF || l.type == AGES_TG_TYPE_HOST_REF) {
            ok = uint64_t(l.data_offset) + 8 <= h.data_bytes;
        } else if (l.type == AGES_TG_TYPE_GRADIENT || l.type == AGES_TG_TYPE_CURVE) {
            const uint32_t floats = l.type == AGES_TG_TYPE_GRADIENT ? 5 : 4;
            ok = l.count >= 1 && l.count <= AGES_TG_MAX_RAMP_STOPS && (l.data_offset & 3u) == 0 &&
                 uint64_t(l.data_offset) + uint64_t(l.count) * floats * 4 <= h.data_bytes;
            // Elements are finite and sorted by their first field.
            float previous = 0;
            for (uint32_t k = 0; ok && k < l.count; ++k) {
                float v[5] = {0, 0, 0, 0, 0};
                memcpy(v, g.data + l.data_offset + size_t(k) * floats * 4, floats * 4);
                for (uint32_t c = 0; c < floats; ++c) ok = ok && __builtin_isfinite(v[c]);
                ok = ok && (k == 0 || v[0] >= previous);
                previous = v[0];
            }
        } else {
            ok = false;
        }
        if (!ok) diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad literal");
    }
}

void check_params(const Graph& g, const Host& host, Diagnostics* diags)
{
    const ages_tg_graph_header& h = *g.header;
    HashMap64 names(host);
    for (uint32_t i = 0; i < h.param_count; ++i) {
        const ages_tg_param_def& p = g.params[i];
        const bool type_ok = numeric_type(p.type) || p.type == AGES_TG_TYPE_IMAGE_REF;
        const bool literal_ok = p.def_literal == AGES_TG_NONE ||
                                (p.def_literal < h.literal_count && g.literals[p.def_literal].type == p.type);
        if (!type_ok || !literal_ok || p.name_str >= h.string_bytes ||
            p.name_id != ages_name_id(g.strings + p.name_str) || !finite4(p.def_value) ||
            !__builtin_isfinite(p.min_value) || !__builtin_isfinite(p.max_value) || p.min_value > p.max_value) {
            diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad graph parameter");
            continue;
        }
        if (names.find(p.name_id, nullptr)) diags->add(0, AGES_ERR_INVALID_ARG, AGES_TG_NONE, "duplicate parameter name");
        else if (!names.set(p.name_id, i)) diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
    }
}

void check_binding(const Catalog& c, const Graph& g, const ages_tg_node_def& n, uint32_t op, uint32_t pin,
                   const ages_tg_binding_def& b, Diagnostics* diags)
{
    const ages_tg_graph_header& h = *g.header;
    const PinDef& p = c.pin(op, pin);
    switch (b.kind) {
    case AGES_TG_BIND_DEFAULT:
        return;
    case AGES_TG_BIND_EDGE:
        if (b.a >= h.node_count || b.b != 0)
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, pin, "edge out of range");
        else if (p.pin_class != AGES_TG_PIN_INPUT || p.type != AGES_TG_TYPE_IMAGE)
            diags->add(n.uid, AGES_TG_ERR_TYPE_MISMATCH, pin, "this pin cannot take a connection");
        return;
    case AGES_TG_BIND_LITERAL:
        if (b.a >= h.literal_count)
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, pin, "literal out of range");
        else if (!value_fits(p.type, g.literals[b.a].type))
            diags->add(n.uid, AGES_TG_ERR_TYPE_MISMATCH, pin, "value type does not match the pin");
        return;
    case AGES_TG_BIND_PARAM:
        if (b.a >= h.param_count)
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, pin, "parameter out of range");
        else if (!value_fits(p.type, g.params[b.a].type))
            diags->add(n.uid, AGES_TG_ERR_TYPE_MISMATCH, pin, "parameter type does not match the pin");
        return;
    default:
        diags->add(n.uid, AGES_ERR_CORRUPT_DATA, pin, "unknown binding kind");
    }
}

void check_nodes(const Catalog& c, const Graph& g, const Host& host, Diagnostics* diags)
{
    const ages_tg_graph_header& h = *g.header;
    HashMap64 uids(host);
    for (uint32_t i = 0; i < h.node_count; ++i) {
        const ages_tg_node_def& n = g.nodes[i];
        if (n.uid == 0 || uids.find(n.uid, nullptr)) {
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "node uid is zero or duplicated");
        } else if (!uids.set(n.uid, i)) {
            diags->add(n.uid, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
            return;
        }
        const uint32_t op = c.find(n.op_kind);
        if (op == OP_COUNT || n.op_version == 0 || n.op_version > kOpVersion) {
            diags->add(n.uid, AGES_TG_ERR_UNKNOWN_OP, AGES_TG_NONE, "unknown node type or newer version");
            continue;
        }
        const bool absolute_ok = n.size_mode != AGES_TG_SIZE_ABSOLUTE || (valid_log2(n.size_x) && valid_log2(n.size_y));
        const bool bias_ok = n.size_mode != AGES_TG_SIZE_INPUT ||
                             (n.size_x >= -AGES_TG_MAX_SIZE_LOG2 && n.size_x <= AGES_TG_MAX_SIZE_LOG2 &&
                              n.size_y >= -AGES_TG_MAX_SIZE_LOG2 && n.size_y <= AGES_TG_MAX_SIZE_LOG2);
        if (n.size_mode < AGES_TG_SIZE_GRAPH || n.size_mode > AGES_TG_SIZE_ABSOLUTE || !absolute_ok || !bias_ok ||
            !valid_format(n.format) || n.name_str >= h.string_bytes)
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad node size, format or name");
        if (n.binding_begin > h.binding_count || n.binding_count > h.binding_count - n.binding_begin ||
            n.binding_count > c.pin_count(op)) {
            diags->add(n.uid, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad binding range");
            continue;
        }
        for (uint32_t pin = 0; pin < n.binding_count; ++pin)
            check_binding(c, g, n, op, pin, g.bindings[n.binding_begin + pin], diags);
    }
}

void check_outputs(const Graph& g, const Host& host, Diagnostics* diags)
{
    const ages_tg_graph_header& h = *g.header;
    HashMap64 names(host);
    for (uint32_t i = 0; i < h.output_count; ++i) {
        const ages_tg_output_def& o = g.outputs[i];
        if (o.node >= h.node_count || o.pin != 0 || (o.log2_width != 0 && !valid_log2(o.log2_width)) ||
            (o.log2_height != 0 && !valid_log2(o.log2_height)) || !valid_format(o.format) ||
            o.name_str >= h.string_bytes || o.name_id != ages_name_id(g.strings + o.name_str)) {
            diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad graph output");
            continue;
        }
        if (names.find(o.name_id, nullptr)) diags->add(0, AGES_ERR_INVALID_ARG, AGES_TG_NONE, "duplicate output name");
        else if (!names.set(o.name_id, i)) diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
    }
}

// Kahn's algorithm. Nodes are queued in index order, so the order is stable.
// Only called once every edge is known to be in range.
bool sort_nodes(const Catalog& c, Graph* g, const Host& host, Diagnostics* diags)
{
    const uint32_t count = g->header->node_count;
    g->order = host.alloc<uint32_t>(count ? count : 1);
    Array<uint32_t> waiting(host, AGES_MEM_TEMP);  // unsorted sources per node
    Array<uint32_t> first(host, AGES_MEM_TEMP);    // consumer lists
    Array<uint32_t> next(host, AGES_MEM_TEMP);
    Array<uint32_t> consumer(host, AGES_MEM_TEMP);
    if (!g->order || !waiting.resize(count) || !first.resize(count)) {
        diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) first[i] = AGES_TG_NONE;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_tg_node_def& n = g->nodes[i];
        const uint32_t op = c.find(n.op_kind);
        for (uint32_t pin = 0; pin < n.binding_count && pin < c.pin_count(op); ++pin) {
            const ages_tg_binding_def& b = g->bindings[n.binding_begin + pin];
            if (b.kind != AGES_TG_BIND_EDGE) continue;
            const uint32_t edge = consumer.size();
            if (!consumer.push(i) || !next.push(first[b.a])) {
                diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
                return false;
            }
            first[b.a] = edge;
            ++waiting[i];
        }
    }
    uint32_t sorted = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (!waiting[i]) g->order[sorted++] = i;
    for (uint32_t at = 0; at < sorted; ++at)
        for (uint32_t e = first[g->order[at]]; e != AGES_TG_NONE; e = next[e])
            if (--waiting[consumer[e]] == 0) g->order[sorted++] = consumer[e];
    if (sorted == count) return true;
    for (uint32_t i = 0; i < count; ++i)
        if (waiting[i]) diags->add(g->nodes[i].uid, AGES_TG_ERR_CYCLE, AGES_TG_NONE, "node is part of or follows a cycle");
    return false;
}

}  // namespace

ages_result parse_graph(const Catalog& c, const Host& host, const void* blob, uint64_t size, Diagnostics* diags,
                        Graph** out_graph)
{
    *out_graph = nullptr;
    if (!blob || size < sizeof(ages_tg_graph_header) || size > 0x7FFFFFFFull || (size & 7u) != 0) {
        diags->add(0, AGES_ERR_CORRUPT_DATA, AGES_TG_NONE, "bad blob size");
        return diags->first_error;
    }
    Graph* g = host.alloc<Graph>(1, AGES_MEM_ASSET);
    if (!g) {
        diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
        return diags->first_error;
    }
    memset(static_cast<void*>(g), 0, sizeof(*g));
    g->storage = host.alloc<uint64_t>(size / 8, AGES_MEM_ASSET);
    if (!g->storage) {
        diags->add(0, AGES_ERR_OUT_OF_MEMORY, AGES_TG_NONE, "out of memory");
        free_graph(host, g);
        return diags->first_error;
    }
    memcpy(g->storage, blob, size_t(size));
    if (map_sections(g, size, diags)) {
        check_literals(*g, diags);
        // Parameter and node checks read literals, so those must be sound first.
        if (diags->first_error == AGES_OK) {
            check_params(*g, host, diags);
            check_nodes(c, *g, host, diags);
            check_outputs(*g, host, diags);
        }
        if (diags->first_error == AGES_OK) sort_nodes(c, g, host, diags);
    }
    if (diags->first_error != AGES_OK) {
        free_graph(host, g);
        return diags->first_error;
    }
    *out_graph = g;
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages
