// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our version of what 5.9's FOperatorBuilder does with a graph: check it, order it,
// connect every input to the slot it reads.
#include "src/plan.hpp"

#include <string.h>

#include "ages/core/hash_map.hpp"
#include "epic/graph/graph_algo.hpp"
#include "epic/graph/variable_ops.hpp"
#include "src/node_runtime.hpp"
#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

struct Variable {
    uint32_t setter = AGES_AG_NONE; // node index
    uint32_t delayed_read = 0;      // a get_delayed node exists
};

struct Builder {
    const Host& host;
    Plan& plan;
    Array<Variable> vars;
    Array<uint32_t> literal_slot; // per literal, AGES_AG_NONE until used as a value

    Builder(const Host& h, Plan& p) : host(h), plan(p), vars(h), literal_slot(h) {}

    bool add_slot(const PlanSlot& s, uint32_t* index)
    {
        *index = plan.slots.size();
        return plan.slots.push(s);
    }

    bool literal_value_slot(uint32_t literal, uint32_t* index)
    {
        if (literal_slot[literal] == AGES_AG_NONE) {
            PlanSlot s = {};
            s.type = plan.view.literals[literal].type;
            s.kind = kSlotLiteral;
            plan_literal_value(plan, literal, &s);
            s.capacity = s.count;
            if (!add_slot(s, &literal_slot[literal])) return false;
        }
        *index = literal_slot[literal];
        return true;
    }

    bool default_slot(const OpVertex& v, uint32_t node, uint32_t* index)
    {
        PlanSlot s = {};
        s.type = v.type;
        s.kind = kSlotDefault;
        s.source = node;
        if (!type_is_array(v.type)) s.bits = v.type == AGES_AG_TYPE_STRING ? 0 : v.default_bits;
        return add_slot(s, index);
    }

    // The slot that holds the value of binding `b` (not a default). A var.get output
    // is an alias of whatever its variable's setter reads; follow the chain.
    ages_result bound_slot(const ages_ag_binding_def& b, uint32_t depth, uint32_t* index)
    {
        if (b.kind == AGES_AG_BIND_INPUT) {
            *index = plan.graph_input_slots[b.a];
            return AGES_OK;
        }
        if (b.kind == AGES_AG_BIND_LITERAL)
            return literal_value_slot(b.a, index) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
        const PlanNode& src = plan.nodes[b.a];
        if (src.var_role == kVarGet && vars[src.variable].setter != AGES_AG_NONE) {
            if (depth > vars.size()) return AGES_ERR_CORRUPT_DATA; // a variable set from itself
            const uint32_t setter = vars[src.variable].setter;
            const ages_ag_node_def& d = plan.view.nodes[setter];
            if (d.binding_count && plan.view.bindings[d.binding_begin].kind != AGES_AG_BIND_DEFAULT)
                return bound_slot(plan.view.bindings[d.binding_begin], depth + 1, index);
            *index = plan.input_slots[plan.nodes[setter].first_input];
            return *index == AGES_AG_NONE ? AGES_ERR_INTERNAL : AGES_OK;
        }
        *index = plan.output_slots[src.first_output + b.b];
        return AGES_OK;
    }

    ages_result build()
    {
        const GraphView& v = plan.view;
        const uint32_t node_count = v.header->node_count;
        const uint32_t var_count = v.header->variable_count;
        if (!vars.resize(var_count) || !literal_slot.resize(v.header->literal_count) ||
            !plan.nodes.resize(node_count) || !plan.graph_input_slots.resize(v.header->input_count) ||
            !plan.graph_output_slots.resize(v.header->output_count) || !plan.delayed_slots.resize(var_count))
            return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < var_count; ++i) vars[i] = Variable{};
        for (uint32_t i = 0; i < literal_slot.size(); ++i) literal_slot[i] = AGES_AG_NONE;

        // Graph inputs.
        for (uint32_t i = 0; i < v.header->input_count; ++i) {
            const ages_ag_input_def& d = v.inputs[i];
            PlanSlot s = {};
            s.type = d.type;
            s.kind = kSlotInput;
            s.source = i;
            if (d.default_literal != AGES_AG_NONE) plan_literal_value(plan, d.default_literal, &s);
            s.capacity = d.array_capacity;
            if (!add_slot(s, &plan.graph_input_slots[i])) return AGES_ERR_OUT_OF_MEMORY;
            if (d.role == AGES_AG_ROLE_PLAY) plan.play_input = i;
        }
        // Variables' delayed slots.
        for (uint32_t i = 0; i < var_count; ++i) {
            const ages_ag_variable_def& d = v.variables[i];
            PlanSlot s = {};
            s.type = d.type;
            s.kind = kSlotDelayed;
            s.source = i;
            if (d.default_literal != AGES_AG_NONE) plan_literal_value(plan, d.default_literal, &s);
            s.capacity = d.array_capacity;
            if (!add_slot(s, &plan.delayed_slots[i])) return AGES_ERR_OUT_OF_MEMORY;
        }

        // Nodes, variable use, and a slot per op output.
        uint32_t inputs = 0, edges_bound = 0;
        for (uint32_t i = 0; i < node_count; ++i) {
            const ages_ag_node_def& d = v.nodes[i];
            PlanNode& n = plan.nodes[i];
            const OpDesc* op = catalog_->find(d.op_kind);
            n.op = op;
            n.uid = d.uid;
            n.kind_id = d.op_kind;
            n.config_literal = d.config_literal;
            int32_t var_type = 0;
            n.var_role = variable_op_role(*op, &var_type);
            n.variable = n.var_role == kVarNone ? AGES_AG_NONE : (uint32_t)v.literals[d.config_literal].bits;
            if (n.var_role == kVarSet) {
                if (vars[n.variable].setter != AGES_AG_NONE) {
                    host.logf(AGES_LOG_ERROR, "audiograph", "graph blob: variable %u is set twice", n.variable);
                    return AGES_ERR_CORRUPT_DATA;
                }
                vars[n.variable].setter = i;
            } else if (n.var_role == kVarGetDelayed) {
                vars[n.variable].delayed_read = 1;
            }
            n.holds = 0;
            for (uint32_t k = 0; k < op->input_count; ++k)
                if (type_element(op->inputs[k].type) == AGES_AG_TYPE_BUFFER) n.holds = kNodeBufferHolds;
            n.first_input = inputs;
            inputs += op->input_count;
            edges_bound += d.binding_count;
        }
        if (!plan.input_slots.resize(inputs)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < inputs; ++i) plan.input_slots[i] = AGES_AG_NONE;
        for (uint32_t i = 0; i < node_count; ++i) {
            PlanNode& n = plan.nodes[i];
            n.first_output = plan.output_slots.size();
            n.output_count = n.var_role == kVarSet ? 1u : n.op->output_count;
            if (n.var_role == kVarSet) {
                const uint32_t slot = vars[n.variable].delayed_read ? plan.delayed_slots[n.variable] : AGES_AG_NONE;
                if (!plan.output_slots.push(slot)) return AGES_ERR_OUT_OF_MEMORY;
            } else if (n.var_role == kVarGet) {
                // Patched below if the variable has a setter.
                if (!plan.output_slots.push(plan.delayed_slots[n.variable])) return AGES_ERR_OUT_OF_MEMORY;
            } else if (n.var_role == kVarGetDelayed) {
                if (!plan.output_slots.push(plan.delayed_slots[n.variable])) return AGES_ERR_OUT_OF_MEMORY;
            } else {
                for (uint32_t k = 0; k < n.op->output_count; ++k) {
                    PlanSlot s = {};
                    s.type = n.op->outputs[k].type;
                    s.kind = kSlotOutput;
                    s.source = i;
                    uint32_t slot;
                    if (!add_slot(s, &slot) || !plan.output_slots.push(slot)) return AGES_ERR_OUT_OF_MEMORY;
                }
            }
        }

        // Execution order: edges, order edges, and the variable rules (Set before
        // Get, Get Delayed before Set).
        Array<GraphEdge> edges(host);
        if (!edges.reserve(edges_bound + v.header->order_count + node_count)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < node_count; ++i) {
            const ages_ag_node_def& d = v.nodes[i];
            for (uint32_t k = 0; k < d.binding_count; ++k) {
                const ages_ag_binding_def& b = v.bindings[d.binding_begin + k];
                if (b.kind == AGES_AG_BIND_EDGE && !edges.push({b.a, i})) return AGES_ERR_OUT_OF_MEMORY;
            }
            const PlanNode& n = plan.nodes[i];
            if (n.var_role == kVarGet || n.var_role == kVarGetDelayed) {
                const uint32_t setter = vars[n.variable].setter;
                if (setter == AGES_AG_NONE) continue;
                const GraphEdge e = n.var_role == kVarGet ? GraphEdge{setter, i} : GraphEdge{i, setter};
                if (!edges.push(e)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        for (uint32_t i = 0; i < v.header->order_count; ++i)
            if (!edges.push({v.orders[i].before, v.orders[i].after})) return AGES_ERR_OUT_OF_MEMORY;
        if (!plan.order.resize(node_count)) return AGES_ERR_OUT_OF_MEMORY;
        ages_result r = depth_first_topological_sort(host, node_count, edges.data(), edges.size(), plan.order.data());
        if (r < 0) {
            if (r == AGES_ERR_CORRUPT_DATA) host.logf(AGES_LOG_ERROR, "audiograph", "graph blob: cycle");
            return r;
        }

        // Inputs, in execution order so that sources are already connected.
        for (uint32_t o = 0; o < node_count; ++o) {
            const uint32_t i = plan.order[o];
            const ages_ag_node_def& d = v.nodes[i];
            PlanNode& n = plan.nodes[i];
            for (uint32_t k = 0; k < n.op->input_count; ++k) {
                uint32_t slot = AGES_AG_NONE;
                const bool bound = k < d.binding_count && v.bindings[d.binding_begin + k].kind != AGES_AG_BIND_DEFAULT;
                if (bound) {
                    if (k < 64) n.bound_inputs |= (uint64_t)1 << k;
                    r = bound_slot(v.bindings[d.binding_begin + k], 0, &slot);
                    if (r < 0) return r;
                } else if (!default_slot(n.op->inputs[k], i, &slot)) {
                    return AGES_ERR_OUT_OF_MEMORY;
                }
                plan.input_slots[n.first_input + k] = slot;
            }
            // Capacities of this node's array outputs, from its inputs.
            if (n.var_role != kVarNone) continue;
            for (uint32_t k = 0; k < n.op->output_count; ++k) {
                PlanSlot& s = plan.slots[plan.output_slots[n.first_output + k]];
                if (!type_is_array(s.type)) continue;
                uint64_t sum = 0;
                bool any = false;
                for (uint32_t a = 0; a < n.op->input_count; ++a) {
                    if (n.op->inputs[a].type != s.type) continue;
                    any = true;
                    sum += plan.slots[plan.input_slots[n.first_input + a]].capacity;
                }
                s.capacity = !any || sum > AGES_AG_MAX_ARRAY ? AGES_AG_MAX_ARRAY : (uint32_t)sum;
            }
        }
        // var.get outputs alias their setter's value.
        for (uint32_t i = 0; i < node_count; ++i) {
            const PlanNode& n = plan.nodes[i];
            if (n.var_role != kVarGet || vars[n.variable].setter == AGES_AG_NONE) continue;
            const PlanNode& setter = plan.nodes[vars[n.variable].setter];
            plan.output_slots[n.first_output] = plan.input_slots[setter.first_input];
        }

        // Graph outputs and roles.
        for (uint32_t i = 0; i < v.header->output_count; ++i) {
            const ages_ag_output_def& d = v.outputs[i];
            r = bound_slot(d.source, 0, &plan.graph_output_slots[i]);
            if (r < 0) return r;
            if (d.role == AGES_AG_ROLE_FINISHED) plan.finished_output = i;
            else if (d.role >= AGES_AG_ROLE_CHANNEL0)
                plan.channel_output[d.role - AGES_AG_ROLE_CHANNEL0] = i;
        }
        plan.channels = v.header->channels;

        // Triggers nothing else advances.
        for (uint32_t i = 0; i < plan.slots.size(); ++i) {
            const PlanSlot& s = plan.slots[i];
            if (s.type != AGES_AG_TYPE_TRIGGER || s.kind == kSlotOutput) continue;
            if (s.kind == kSlotDelayed && vars[s.source].setter != AGES_AG_NONE) continue; // Set rewrites it
            if (!plan.owned_triggers.push(i)) return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }

    const CatalogIndex* catalog_ = nullptr;
};

} // namespace

void plan_literal_value(const Plan& plan, uint32_t literal, PlanSlot* slot)
{
    const ages_ag_literal_def& l = plan.view.literals[literal];
    if (type_is_array(l.type)) {
        slot->elements = plan.view.literal_data + l.bits;
        slot->count = l.count;
    } else {
        slot->bits = l.bits;
        if (l.type == AGES_AG_TYPE_STRING) slot->string_length = (uint32_t)strlen(plan.view.strings + l.bits);
    }
}

ages_result plan_create(const Host& host, const CatalogIndex& catalog, const void* data, uint64_t size, bool retain,
                        Plan** out)
{
    if (!data || !size || size > 0xFFFFFFFFull) return AGES_ERR_INVALID_ARG;
    Plan* plan = host.create<Plan>(host);
    if (!plan) return AGES_ERR_OUT_OF_MEMORY;
    if (retain && !((uintptr_t)data % 8)) {
        plan->blob = static_cast<const uint8_t*>(data);
    } else {
        plan->owned_blob = static_cast<uint8_t*>(host.alloc_bytes(size, 8, AGES_MEM_ASSET));
        if (!plan->owned_blob) {
            plan_release(plan);
            return AGES_ERR_OUT_OF_MEMORY;
        }
        memcpy(plan->owned_blob, data, (size_t)size);
        plan->blob = plan->owned_blob;
    }
    plan->blob_size = size;
    ages_result r = graph_validate(host, catalog, plan->blob, size, &plan->view);
    if (r == AGES_OK) {
        Builder b(host, *plan);
        b.catalog_ = &catalog;
        r = b.build();
    }
    if (r < 0) {
        plan_release(plan);
        return r;
    }
    *out = plan;
    return AGES_OK;
}

void plan_add_ref(Plan* plan) { ++plan->refs; }

void plan_release(Plan* plan)
{
    if (!plan || --plan->refs) return;
    const Host host = plan->host;
    host.free(plan->owned_blob);
    host.destroy(plan);
}

} // namespace ag
} // namespace ages
