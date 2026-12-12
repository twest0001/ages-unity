// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Builds "AAGR" graph blobs for tests, fixtures and ages_ag_render (the C# compiler of
// the editor binding must produce the same bytes for the same graph).
//
//     BlobBuilder b;
//     const uint32_t sine = b.add_node("ages.osc.sine.audio");
//     b.set_float(sine, "Frequency", 220.0f);
//     const uint32_t out = b.add_output("Out Mono", AGES_AG_TYPE_AUDIO, AGES_AG_ROLE_CHANNEL0);
//     b.output_from_node(out, sine, "Audio");
//     b.layout(AGES_AG_LAYOUT_MONO);
//     std::vector<uint8_t> blob = b.finish();
//
// Nodes get uid 1000 + index unless set_uid is called. Every input starts as
// AGES_AG_BIND_DEFAULT. Unknown op or vertex names abort the test.
#ifndef AGES_AG_BLOB_BUILDER_HPP
#define AGES_AG_BLOB_BUILDER_HPP

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "ages/ages_audiograph.h"
#include "src/catalog.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace test {

class BlobBuilder {
public:
    BlobBuilder() : strings_(1, '\0') {}

    // ---- literals ------------------------------------------------------------
    uint32_t literal(int32_t type, uint64_t bits, uint32_t count = 1)
    {
        literals.push_back(ages_ag_literal_def{type, count, bits});
        return (uint32_t)literals.size() - 1;
    }
    uint32_t lit_float(float v)
    {
        uint32_t b;
        memcpy(&b, &v, 4);
        return literal(AGES_AG_TYPE_FLOAT, b);
    }
    uint32_t lit_int(int32_t v) { return literal(AGES_AG_TYPE_INT32, (uint32_t)v); }
    uint32_t lit_enum(int32_t v) { return literal(AGES_AG_TYPE_ENUM, (uint32_t)v); }
    uint32_t lit_bool(bool v) { return literal(AGES_AG_TYPE_BOOL, v ? 1 : 0); }
    uint32_t lit_time(double v)
    {
        uint64_t b;
        memcpy(&b, &v, 8);
        return literal(AGES_AG_TYPE_TIME, b);
    }
    uint32_t lit_buffer(uint64_t id) { return literal(AGES_AG_TYPE_BUFFER, id); }
    uint32_t lit_trigger(bool fire) { return literal(AGES_AG_TYPE_TRIGGER, fire ? 1 : 0); }
    uint32_t lit_string(const char* s) { return literal(AGES_AG_TYPE_STRING, add_string(s)); }
    template <class T>
    uint32_t lit_array(int32_t element_type, const std::vector<T>& values)
    {
        while (literal_data.size() % 8) literal_data.push_back(0);
        const uint64_t at = literal_data.size();
        const uint8_t* p = reinterpret_cast<const uint8_t*>(values.data());
        literal_data.insert(literal_data.end(), p, p + values.size() * sizeof(T));
        return literal(element_type | AGES_AG_TYPE_ARRAY, at, (uint32_t)values.size());
    }

    // ---- nodes ---------------------------------------------------------------
    uint32_t add_node(const char* op_name, const char* debug_name = nullptr)
    {
        const OpDesc* op = catalog_find_name(op_name);
        if (!op) die("unknown op", op_name);
        return add_node_desc(*op, debug_name);
    }
    uint32_t add_node_desc(const OpDesc& op, const char* debug_name = nullptr)
    {
        Node n;
        n.op = &op;
        n.def = {};
        n.def.uid = 1000 + nodes.size();
        n.def.op_kind = ages_name_id(op.name);
        n.def.op_version = op.op_version;
        n.def.config_literal = AGES_AG_NONE;
        n.def.name_str = debug_name ? add_string(debug_name) : 0;
        n.bindings.assign(op.input_count, ages_ag_binding_def{AGES_AG_BIND_DEFAULT, 0, 0, 0});
        nodes.push_back(n);
        return (uint32_t)nodes.size() - 1;
    }
    void set_uid(uint32_t node, uint64_t uid) { nodes[node].def.uid = uid; }
    void config(uint32_t node, uint32_t literal_index) { nodes[node].def.config_literal = literal_index; }

    // ---- bindings (inputs by name) ------------------------------------------
    uint32_t in_index(uint32_t node, const char* name) const
    {
        const OpDesc& op = *nodes[node].op;
        for (uint32_t i = 0; i < op.input_count; ++i)
            if (!strcmp(op.inputs[i].name, name)) return i;
        die("no input", name);
    }
    uint32_t out_index(uint32_t node, const char* name) const
    {
        const OpDesc& op = *nodes[node].op;
        for (uint32_t i = 0; i < op.output_count; ++i)
            if (!strcmp(op.outputs[i].name, name)) return i;
        die("no output", name);
    }
    ages_ag_binding_def& binding(uint32_t node, const char* input) { return nodes[node].bindings[in_index(node, input)]; }
    void edge(uint32_t dst, const char* input, uint32_t src, const char* output)
    {
        binding(dst, input) = {AGES_AG_BIND_EDGE, src, out_index(src, output), 0};
    }
    void bind_literal(uint32_t node, const char* input, uint32_t literal_index)
    {
        binding(node, input) = {AGES_AG_BIND_LITERAL, literal_index, 0, 0};
    }
    void bind_input(uint32_t node, const char* input, uint32_t graph_input)
    {
        binding(node, input) = {AGES_AG_BIND_INPUT, graph_input, 0, 0};
    }
    void set_float(uint32_t node, const char* input, float v) { bind_literal(node, input, lit_float(v)); }
    void set_int(uint32_t node, const char* input, int32_t v) { bind_literal(node, input, lit_int(v)); }
    void set_enum(uint32_t node, const char* input, int32_t v) { bind_literal(node, input, lit_enum(v)); }
    void set_bool(uint32_t node, const char* input, bool v) { bind_literal(node, input, lit_bool(v)); }
    void set_time(uint32_t node, const char* input, double v) { bind_literal(node, input, lit_time(v)); }
    void set_buffer(uint32_t node, const char* input, uint64_t id) { bind_literal(node, input, lit_buffer(id)); }

    // ---- graph vertices --------------------------------------------------------
    uint32_t add_input(const char* name, int32_t type, uint32_t role = AGES_AG_ROLE_NONE,
                       uint32_t default_literal = AGES_AG_NONE, uint32_t flags = 0, uint32_t array_capacity = 0,
                       uint32_t enum_id = 0)
    {
        ages_ag_input_def d = {ages_name_id(name), add_string(name), type, enum_id, role, flags,
                               default_literal, array_capacity};
        inputs.push_back(d);
        return (uint32_t)inputs.size() - 1;
    }
    uint32_t add_output(const char* name, int32_t type, uint32_t role = AGES_AG_ROLE_NONE, uint32_t flags = 0)
    {
        ages_ag_output_def d = {};
        d.name_id = ages_name_id(name);
        d.name_str = add_string(name);
        d.type = type;
        d.role = role;
        d.flags = flags;
        outputs.push_back(d);
        return (uint32_t)outputs.size() - 1;
    }
    void output_from_node(uint32_t output, uint32_t node, const char* node_output)
    {
        outputs[output].source = {AGES_AG_BIND_EDGE, node, out_index(node, node_output), 0};
    }
    void output_from_literal(uint32_t output, uint32_t literal_index)
    {
        outputs[output].source = {AGES_AG_BIND_LITERAL, literal_index, 0, 0};
    }
    void output_from_input(uint32_t output, uint32_t graph_input)
    {
        outputs[output].source = {AGES_AG_BIND_INPUT, graph_input, 0, 0};
    }
    uint32_t add_variable(int32_t type, uint32_t default_literal = AGES_AG_NONE, uint32_t array_capacity = 0,
                          uint32_t enum_id = 0)
    {
        variables.push_back(ages_ag_variable_def{type, enum_id, default_literal, array_capacity});
        return (uint32_t)variables.size() - 1;
    }
    void order(uint32_t before, uint32_t after) { orders.push_back(ages_ag_order_def{before, after}); }
    void layout(uint32_t l) { layout_ = l; }

    // ---- the blob ----------------------------------------------------------------
    std::vector<uint8_t> finish() const
    {
        std::vector<uint8_t> out(sizeof(ages_ag_graph_header), 0);
        const auto section = [&](const void* data, size_t bytes) {
            while (out.size() % 8) out.push_back(0);
            const uint8_t* p = static_cast<const uint8_t*>(data);
            out.insert(out.end(), p, p + bytes);
        };
        std::vector<ages_ag_node_def> defs;
        std::vector<ages_ag_binding_def> bindings;
        for (const Node& n : nodes) {
            ages_ag_node_def d = n.def;
            d.binding_begin = (uint32_t)bindings.size();
            d.binding_count = (uint32_t)n.bindings.size();
            bindings.insert(bindings.end(), n.bindings.begin(), n.bindings.end());
            defs.push_back(d);
        }
        section(defs.data(), defs.size() * sizeof defs[0]);
        section(bindings.data(), bindings.size() * sizeof bindings[0]);
        section(inputs.data(), inputs.size() * sizeof(ages_ag_input_def));
        section(outputs.data(), outputs.size() * sizeof(ages_ag_output_def));
        section(literals.data(), literals.size() * sizeof(ages_ag_literal_def));
        std::vector<uint8_t> data = literal_data;
        while (data.size() % 8) data.push_back(0);
        section(data.data(), data.size());
        section(orders.data(), orders.size() * sizeof(ages_ag_order_def));
        section(variables.data(), variables.size() * sizeof(ages_ag_variable_def));
        section(strings_.data(), strings_.size());

        uint32_t channels = 0;
        for (const ages_ag_output_def& o : outputs)
            if (o.role >= AGES_AG_ROLE_CHANNEL0) ++channels;

        ages_ag_graph_header h = {};
        h.magic = AGES_AG_GRAPH_MAGIC;
        h.version = AGES_AG_GRAPH_VERSION;
        h.header_size = sizeof h;
        h.total_size = (uint32_t)out.size();
        h.node_count = (uint32_t)defs.size();
        h.binding_count = (uint32_t)bindings.size();
        h.input_count = (uint32_t)inputs.size();
        h.output_count = (uint32_t)outputs.size();
        h.literal_count = (uint32_t)literals.size();
        h.literal_bytes = (uint32_t)data.size();
        h.order_count = (uint32_t)orders.size();
        h.variable_count = (uint32_t)variables.size();
        h.string_bytes = (uint32_t)strings_.size();
        h.layout = layout_;
        h.channels = channels;
        h.content_hash = content_hash(out.data() + sizeof h, out.size() - sizeof h);
        memcpy(out.data(), &h, sizeof h);
        return out;
    }
    static uint64_t content_hash(const void* data, size_t size)
    {
        uint64_t h = 14695981039346656037ull;
        for (size_t i = 0; i < size; ++i) h = (h ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
        return h;
    }

    // Public so tests can break things on purpose.
    struct Node {
        const OpDesc* op;
        ages_ag_node_def def;
        std::vector<ages_ag_binding_def> bindings;
    };
    std::vector<Node> nodes;
    std::vector<ages_ag_input_def> inputs;
    std::vector<ages_ag_output_def> outputs;
    std::vector<ages_ag_literal_def> literals;
    std::vector<uint8_t> literal_data;
    std::vector<ages_ag_order_def> orders;
    std::vector<ages_ag_variable_def> variables;

    uint32_t add_string(const char* s)
    {
        if (!*s) return 0;
        const uint32_t at = (uint32_t)strings_.size();
        strings_.insert(strings_.end(), s, s + strlen(s) + 1);
        return at;
    }

private:
    [[noreturn]] static void die(const char* what, const char* detail)
    {
        fprintf(stderr, "BlobBuilder: %s: %s\n", what, detail);
        exit(1);
    }
    std::vector<char> strings_;
    uint32_t layout_ = AGES_AG_LAYOUT_NONE;
};

} // namespace test
} // namespace ag
} // namespace ages

#endif
