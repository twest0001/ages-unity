// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Checks a graph description before the compiler reads it: every count, index,
// string range and enum, then that links and loop terminals agree on type and
// data domain. The compiler checks nothing here again.

#include <string.h>

#include "ages/epic/ages_deform_compile.h"

namespace ages {
namespace deform {
namespace {

constexpr uint32_t NONE = 0xFFFFFFFFu;
constexpr uint64_t kMaxTextBytes = 4u * 1024u * 1024u;

struct Validator {
    Host host;
    const ages_deform_graph_desc& d;
    Array<ages_deform_diagnostic>& diags;
    Array<uint32_t> node_graph;  // per node
    Array<uint32_t> pin_node;    // per pin
    Array<uint8_t> linked;       // per input pin
    Array<ExprOp> ops;
    Array<ExprRange> domains;    // per pin
    bool failed = false;
    bool out_of_memory = false;

    Validator(Host h, const ages_deform_graph_desc& desc, Array<ages_deform_diagnostic>& out)
        : host(h), d(desc), diags(out)
    {
    }

    void error(int32_t code, uint32_t node_id, uint32_t pin_id, const char* message)
    {
        epic::diagnose(diags, AGES_DEFORM_SEVERITY_ERROR, code, node_id, pin_id, message);
        failed = true;
    }
    void bad(uint32_t node_id, uint32_t pin_id, const char* message)
    {
        error(AGES_DEFORM_DIAG_BAD_INPUT, node_id, pin_id, message);
    }

    bool string_ok(uint32_t offset, uint32_t length) const
    {
        return offset <= d.text_size && length <= d.text_size - offset;
    }
    bool name_is(const ages_deform_pin& pin, const char* name) const
    {
        return strlen(name) == pin.name_length && memcmp(d.text + pin.name_offset, name, pin.name_length) == 0;
    }
    bool is_identifier(uint32_t offset, uint32_t length) const
    {
        for (uint32_t i = 0; i < length; ++i) {
            const char c = d.text[offset + i];
            const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
            if (!letter && !(i && c >= '0' && c <= '9')) return false;
        }
        return length != 0;
    }

    ExprRange domain(uint32_t offset, uint32_t length, uint32_t node_id, uint32_t pin_id)
    {
        ExprRange range = {0, 0};
        if (!string_ok(offset, length)) {
            bad(node_id, pin_id, "Domain string out of range");
            return range;
        }
        const ages_result r = epic::domain_parse(d.text + offset, length, ops, &range);
        if (r == AGES_ERR_OUT_OF_MEMORY) out_of_memory = true;
        else if (r != AGES_OK) error(AGES_DEFORM_DIAG_EXPRESSION, node_id, pin_id, "Bad data domain");
        return range;
    }

    bool init()
    {
        node_graph.init(host, AGES_MEM_TEMP);
        pin_node.init(host, AGES_MEM_TEMP);
        linked.init(host, AGES_MEM_TEMP);
        ops.init(host, AGES_MEM_TEMP);
        domains.init(host, AGES_MEM_TEMP);
        if (!node_graph.resize(d.node_count) || !pin_node.resize(d.pin_count) || !linked.resize(d.pin_count) ||
            !domains.resize(d.pin_count))
            return false;
        for (uint32_t i = 0; i < d.node_count; ++i) node_graph[i] = NONE;
        for (uint32_t i = 0; i < d.pin_count; ++i) pin_node[i] = NONE;
        return true;
    }

    void graphs()
    {
        for (uint32_t g = 0; g < d.graph_count; ++g) {
            const ages_deform_graph& x = d.graphs[g];
            if (x.type != AGES_DEFORM_GRAPH_SETUP && x.type != AGES_DEFORM_GRAPH_UPDATE &&
                x.type != AGES_DEFORM_GRAPH_TRIGGERED)
                bad(0, 0, "Unknown graph type");
            if (x.first_node > d.node_count || x.node_count > d.node_count - x.first_node) {
                bad(0, 0, "Graph node range out of bounds");
                continue;
            }
            for (uint32_t n = x.first_node; n < x.first_node + x.node_count; ++n) {
                if (node_graph[n] != NONE) bad(d.nodes[n].id, 0, "Node is in two graphs");
                node_graph[n] = g;
            }
        }
        for (uint32_t n = 0; n < d.node_count; ++n)
            if (node_graph[n] == NONE) bad(d.nodes[n].id, 0, "Node is in no graph");
    }

    void nodes()
    {
        for (uint32_t n = 0; n < d.node_count; ++n) {
            const ages_deform_node& x = d.nodes[n];
            if (x.kind < AGES_DEFORM_NODE_KERNEL || x.kind > AGES_DEFORM_NODE_LOOP_RETURN) bad(x.id, 0, "Unknown node kind");
            if (x.flags) bad(x.id, 0, "Reserved node flags are set");
            if (!string_ok(x.name_offset, x.name_length) || !string_ok(x.source_offset, x.source_length) ||
                !string_ok(x.params_offset, x.params_length) || !string_ok(x.domain_offset, x.domain_length))
                bad(x.id, 0, "Node string out of range");
            if (x.first_pin > d.pin_count || x.pin_count > d.pin_count - x.first_pin) {
                bad(x.id, 0, "Node pin range out of bounds");
                continue;
            }
            for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
                if (pin_node[i] != NONE) bad(x.id, d.pins[i].id, "Pin belongs to two nodes");
                pin_node[i] = n;
            }
            switch (x.kind) {
                case AGES_DEFORM_NODE_INTERFACE:
                    if (x.di <= AGES_DEFORM_DI_NONE || x.di > AGES_DEFORM_DI_COMPONENT || x.di == AGES_DEFORM_DI_BUFFER)
                        bad(x.id, 0, "Unknown data interface");
                    break;
                case AGES_DEFORM_NODE_RESOURCE:
                    if (x.ref_index >= d.resource_count) bad(x.id, 0, "Resource index out of bounds");
                    break;
                case AGES_DEFORM_NODE_VARIABLE:
                    if (x.ref_index >= d.variable_count) bad(x.id, 0, "Variable index out of bounds");
                    break;
                case AGES_DEFORM_NODE_LOOP_ENTRY:
                case AGES_DEFORM_NODE_LOOP_RETURN: {
                    const int32_t other = x.kind == AGES_DEFORM_NODE_LOOP_ENTRY ? AGES_DEFORM_NODE_LOOP_RETURN
                                                                                : AGES_DEFORM_NODE_LOOP_ENTRY;
                    if (x.pair_node >= d.node_count || d.nodes[x.pair_node].kind != other ||
                        d.nodes[x.pair_node].pair_node != n || node_graph[x.pair_node] != node_graph[n])
                        error(AGES_DEFORM_DIAG_LOOP, x.id, 0, "Loop terminal has no partner");
                    if (x.kind == AGES_DEFORM_NODE_LOOP_RETURN && x.loop_count > AGES_DEFORM_MAX_LOOP_COUNT)
                        error(AGES_DEFORM_DIAG_LIMIT, x.id, 0, "Loop count is over 32");
                    break;
                }
                case AGES_DEFORM_NODE_KERNEL:
                    if (x.group_size_x > 1024) error(AGES_DEFORM_DIAG_LIMIT, x.id, 0, "Group size is over 1024");
                    if (x.source_length == 0 || (string_ok(x.source_offset, x.source_length) &&
                                                 memchr(d.text + x.source_offset, 0, x.source_length)))
                        error(AGES_DEFORM_DIAG_NO_ENTRY, x.id, 0, "Kernel source is empty or has a NUL byte");
                    domain(x.domain_offset, x.domain_length, x.id, 0);
                    break;
                default: break;
            }
        }
        for (uint32_t i = 0; i < d.pin_count; ++i)
            if (pin_node[i] == NONE) bad(0, d.pins[i].id, "Pin belongs to no node");
    }

    void resources_and_variables()
    {
        for (uint32_t i = 0; i < d.resource_count; ++i) {
            const ages_deform_resource& r = d.resources[i];
            if (!epic::type_is_valid(r.type)) bad(r.id, 0, "Unknown resource type");
            if (r.flags & ~AGES_DEFORM_RESOURCE_PERSISTENT) bad(r.id, 0, "Unknown resource flags");
            if (!string_ok(r.name_offset, r.name_length)) bad(r.id, 0, "Resource name out of range");
            domain(r.domain_offset, r.domain_length, r.id, 0);
        }
        for (uint32_t i = 0; i < d.variable_count; ++i) {
            const ages_deform_variable& v = d.variables[i];
            if (!epic::type_is_valid(v.type)) bad(0, 0, "Unknown variable type");
            if (v.name_length == 0 || !string_ok(v.name_offset, v.name_length)) bad(0, 0, "Variable name out of range");
        }
    }

    // Runs only when node and pin ownership is sound.
    void pins()
    {
        for (uint32_t i = 0; i < d.pin_count; ++i) {
            const ages_deform_pin& p = d.pins[i];
            const ages_deform_node& x = d.nodes[pin_node[i]];
            if (p.direction != AGES_DEFORM_PIN_INPUT && p.direction != AGES_DEFORM_PIN_OUTPUT) {
                bad(x.id, p.id, "Unknown pin direction");
                continue;
            }
            const bool output = p.direction == AGES_DEFORM_PIN_OUTPUT;
            if (!epic::type_is_valid(p.type)) bad(x.id, p.id, "Unknown pin type");
            if (!string_ok(p.name_offset, p.name_length)) {
                bad(x.id, p.id, "Pin name out of range");
                continue;
            }
            domains[i] = domain(p.domain_offset, p.domain_length, x.id, p.id);

            if (p.flags) {
                const bool one_mode = p.flags == AGES_DEFORM_PIN_ATOMIC_ADD || p.flags == AGES_DEFORM_PIN_ATOMIC_MIN ||
                                      p.flags == AGES_DEFORM_PIN_ATOMIC_MAX;
                if (!one_mode || output || x.kind != AGES_DEFORM_NODE_RESOURCE ||
                    (p.type != AGES_DEFORM_TYPE_INT && p.type != AGES_DEFORM_TYPE_UINT))
                    bad(x.id, p.id, "Atomic writes need an int or uint resource input");
            }
            switch (x.kind) {
                case AGES_DEFORM_NODE_KERNEL: {
                    const bool reserved = p.name_length >= 4 && memcmp(d.text + p.name_offset, "Ages", 4) == 0;
                    if (!is_identifier(p.name_offset, p.name_length) || reserved || name_is(p, "KERNEL"))
                        bad(x.id, p.id, "Kernel pin name is not a usable HLSL name");
                    for (uint32_t j = x.first_pin; j < i; ++j) {
                        const ages_deform_pin& q = d.pins[j];
                        if (q.name_length == p.name_length && string_ok(q.name_offset, q.name_length) &&
                            memcmp(d.text + q.name_offset, d.text + p.name_offset, p.name_length) == 0)
                            bad(x.id, p.id, "Two kernel pins share a name");
                    }
                    break;
                }
                case AGES_DEFORM_NODE_INTERFACE: {
                    const epic::DiInfo* info = epic::di_info(x.di);
                    const epic::DiFunction* f =
                        info ? epic::di_find(*info, d.text + p.name_offset, p.name_length) : nullptr;
                    if (!f) bad(x.id, p.id, "Unknown data interface function");
                    else if ((strcmp(f->ret, "void") == 0) == output)
                        bad(x.id, p.id, "Reads are outputs and writes are inputs");
                    break;
                }
                case AGES_DEFORM_NODE_CONSTANT:
                    if (!output) bad(x.id, p.id, "A constant has only outputs");
                    break;
                case AGES_DEFORM_NODE_VARIABLE:
                    if (!output) bad(x.id, p.id, "A variable has only outputs");
                    else if (x.ref_index < d.variable_count && p.type != d.variables[x.ref_index].type)
                        error(AGES_DEFORM_DIAG_TYPE, x.id, p.id, "Pin type differs from the variable");
                    break;
                case AGES_DEFORM_NODE_RESOURCE:
                    if (x.ref_index < d.resource_count && p.type != d.resources[x.ref_index].type)
                        error(AGES_DEFORM_DIAG_TYPE, x.id, p.id, "Pin type differs from the resource");
                    break;
                default: break;
            }
        }
    }

    void links()
    {
        for (uint32_t l = 0; l < d.link_count; ++l) {
            const uint32_t a = d.links[l].from_pin;
            const uint32_t b = d.links[l].to_pin;
            if (a >= d.pin_count || b >= d.pin_count) {
                bad(0, 0, "Link pin index out of bounds");
                continue;
            }
            const uint32_t from = pin_node[a];
            const uint32_t to = pin_node[b];
            const uint32_t node_id = d.nodes[to].id;
            const uint32_t pin_id = d.pins[b].id;
            if (d.pins[a].direction != AGES_DEFORM_PIN_OUTPUT || d.pins[b].direction != AGES_DEFORM_PIN_INPUT) {
                bad(node_id, pin_id, "A link goes from an output to an input");
                continue;
            }
            if (node_graph[from] != node_graph[to]) bad(node_id, pin_id, "Link crosses graphs");
            if (linked[b]) bad(node_id, pin_id, "Input has two links");
            linked[b] = 1;
            if (d.pins[a].type != d.pins[b].type)
                error(AGES_DEFORM_DIAG_TYPE, node_id, pin_id, "Linked pins have different types");
            else if (!epic::domain_equal(ops, domains[a], domains[b]))
                error(AGES_DEFORM_DIAG_DOMAIN, node_id, pin_id, "Linked pins have different data domains");
        }
    }

    // The k-th pairing pin of a loop terminal in one direction, or NONE.
    uint32_t loop_pin(uint32_t node, int32_t direction, uint32_t k) const
    {
        const ages_deform_node& x = d.nodes[node];
        const bool entry_out = x.kind == AGES_DEFORM_NODE_LOOP_ENTRY && direction == AGES_DEFORM_PIN_OUTPUT;
        for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
            const ages_deform_pin& p = d.pins[i];
            if (p.direction != direction || (entry_out && (name_is(p, "Index") || name_is(p, "Count")))) continue;
            if (k-- == 0) return i;
        }
        return NONE;
    }

    // Entry inputs, entry outputs, return inputs and return outputs pair by position.
    void loops()
    {
        for (uint32_t n = 0; n < d.node_count; ++n) {
            const ages_deform_node& x = d.nodes[n];
            if (x.kind != AGES_DEFORM_NODE_LOOP_ENTRY) continue;
            for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
                const ages_deform_pin& p = d.pins[i];
                if (p.direction == AGES_DEFORM_PIN_OUTPUT && (name_is(p, "Index") || name_is(p, "Count")) &&
                    ((p.type != AGES_DEFORM_TYPE_INT && p.type != AGES_DEFORM_TYPE_UINT) || p.domain_length))
                    error(AGES_DEFORM_DIAG_LOOP, x.id, p.id, "Index and Count are single integers");
            }
            for (uint32_t k = 0; k < d.pin_count; ++k) {
                const uint32_t set[4] = {loop_pin(n, AGES_DEFORM_PIN_INPUT, k), loop_pin(n, AGES_DEFORM_PIN_OUTPUT, k),
                                         loop_pin(x.pair_node, AGES_DEFORM_PIN_INPUT, k),
                                         loop_pin(x.pair_node, AGES_DEFORM_PIN_OUTPUT, k)};
                uint32_t present = 0;
                for (uint32_t pin : set) present += pin != NONE ? 1u : 0u;
                if (present == 0) break;
                if (present != 4) {
                    error(AGES_DEFORM_DIAG_LOOP, x.id, 0, "Loop terminals have unpaired pins");
                    break;
                }
                for (uint32_t pin : set)
                    if (d.pins[pin].type != d.pins[set[0]].type ||
                        !epic::domain_equal(ops, domains[pin], domains[set[0]]))
                        error(AGES_DEFORM_DIAG_LOOP, x.id, d.pins[pin].id, "Paired loop pins differ");
            }
        }
    }
};

}  // namespace

ages_result validate_desc(Host host, const ages_deform_graph_desc& desc,
                          Array<ages_deform_diagnostic>& diagnostics)
{
    if (desc.size < sizeof desc || desc.version != AGES_DEFORM_GRAPH_DESC_VERSION) return AGES_ERR_INVALID_ARG;
    if ((desc.graph_count && !desc.graphs) || (desc.node_count && !desc.nodes) || (desc.pin_count && !desc.pins) ||
        (desc.link_count && !desc.links) || (desc.resource_count && !desc.resources) ||
        (desc.variable_count && !desc.variables) || (desc.text_size && !desc.text))
        return AGES_ERR_INVALID_ARG;

    Validator v(host, desc, diagnostics);
    if (desc.graph_count > AGES_DEFORM_MAX_NODES || desc.node_count > AGES_DEFORM_MAX_NODES ||
        desc.pin_count > AGES_DEFORM_MAX_PINS || desc.link_count > AGES_DEFORM_MAX_LINKS ||
        desc.resource_count > AGES_DEFORM_MAX_NODES || desc.variable_count > AGES_DEFORM_MAX_VARIABLES ||
        desc.text_size > kMaxTextBytes) {
        v.error(AGES_DEFORM_DIAG_LIMIT, 0, 0, "The graph is over a size limit");
        return AGES_DEFORM_ERR_GRAPH;
    }
    if (!v.init()) return AGES_ERR_OUT_OF_MEMORY;
    v.graphs();
    v.nodes();
    v.resources_and_variables();
    // Later passes index through node and pin ownership.
    if (!v.failed) v.pins();
    if (!v.failed) v.links();
    if (!v.failed) v.loops();
    if (v.out_of_memory) return AGES_ERR_OUT_OF_MEMORY;
    return v.failed ? AGES_DEFORM_ERR_GRAPH : AGES_OK;
}

}  // namespace deform
}  // namespace ages
