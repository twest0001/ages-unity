// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The seam between src/ (ours) and epic/ (derived). This header is our own code:
// src/ never includes anything from epic/, it only calls what is declared here
// and implemented there. epic/ files may include it.
//
// Rules: header-only C++ from ages_core / ages_animcore, no std::, no
// allocation during execute(), no static constructors.
#ifndef AGES_RIGVM_VM_HPP
#define AGES_RIGVM_VM_HPP

#include <stdint.h>
#include <string.h>

#include "ages/ages_rigvm.h"
#include "ages/ages_rigvm_blob.h"
#include "ages/animcore/space.hpp"
#include "ages/core/rng.hpp"

namespace ages {
namespace rigvm {

// Per-instance element store, implemented in src/hierarchy.cpp. Indices are
// element indices. Reads resolve dirty transforms lazily.
class Hierarchy {
public:
    int32_t find(uint32_t kind, uint32_t name_id) const;  // -1 if absent
    uint32_t count() const;
    int32_t kind(int32_t element) const;
    int32_t parent(int32_t element) const;
    uint32_t name_id(int32_t element) const;
    ages_transform local(int32_t element);
    ages_transform model(int32_t element);
    ages_transform initial_local(int32_t element) const;
    ages_transform initial_model(int32_t element) const;
    // Descendants keep their local transforms and move with the element.
    void set_local(int32_t element, const ages_transform& value);
    // propagate = false keeps the descendants' model transforms.
    void set_model(int32_t element, const ages_transform& value, bool propagate);
    float curve(int32_t element) const;
    void set_curve(int32_t element, float value);
    // Value laid out as ages_rigvm_element_desc.initial_value; limits applied.
    ages_transform control_value(int32_t element) const;
    void set_control_value(int32_t element, const ages_transform& value);

    struct Data;  // defined by src/hierarchy.cpp
    Data* data = nullptr;
};

struct Slice {
    uint32_t count;
    uint32_t index;
};

// One evaluation of one instance.
struct Execution {
    const ages_rigvm_program_header* program;
    const uint8_t* blob;           // the program blob
    const uint16_t* functions;     // [node_count] index into the node table
    uint8_t* work;
    uint8_t* external;
    uint8_t* state;                // node state
    Hierarchy* hierarchy;
    const ages::anim::Space* space;
    ages::Rng* rng;                // saved with the instance
    double time;
    float delta_time;
    ages_transform root_to_world;
    const ages_rigvm_trace_hit* hits;
    uint32_t hit_count;
    ages_rigvm_trace_request* requests;
    uint32_t request_capacity;
    uint32_t request_count;
    uint32_t warnings;             // AGES_RIGVM_WARN_*
    uint32_t instruction_budget;
    uint32_t depth;
    uint32_t evaluation;           // nonzero, new each evaluation (lazy ranges)
    Slice slices[AGES_RIGVM_MAX_DEPTH];
    uint32_t slice_depth;
    ages_rigvm_debug_node* debug;  // [node_count] or null
    uint32_t debug_order;
};

// What a node function sees. Pin indices count non-exec pins in declaration
// order; exec blocks are chosen through set_block().
struct Node {
    Execution* ex;
    const ages_rigvm_node_record* record;
    const uint32_t* operands;
    uint32_t operand_count;

    // Operand storage. The loader has checked class, offset and size.
    uint8_t* ptr(uint32_t pin) const
    {
        const uint32_t op = operands[pin];
        const uint32_t offset = AGES_RIGVM_OPERAND_OFFSET(op);
        switch (AGES_RIGVM_OPERAND_MEMORY(op)) {
        case AGES_RIGVM_MEMORY_WORK: return ex->work + offset;
        case AGES_RIGVM_MEMORY_EXTERNAL: return ex->external + offset;
        default:  // literals are read-only: node functions only write outputs
            return const_cast<uint8_t*>(ex->blob + ex->program->literals_offset + offset);
        }
    }
    template <class T> T get(uint32_t pin) const
    {
        T value;
        memcpy(&value, ptr(pin), sizeof(T));
        return value;
    }
    template <class T> void set(uint32_t pin, const T& value) const { memcpy(ptr(pin), &value, sizeof(T)); }

    // This node's state for the current loop slice (state_stride bytes), zeroed
    // by instance create and reset. Null for stateless nodes.
    uint8_t* state() const;
    // Control flow: the name id of the block the following JUMP_TO_BRANCH takes.
    // The compiler gives such nodes a hidden NAME output as the last operand.
    void set_block(uint32_t label_id) const { set<uint32_t>(operand_count - 1, label_id); }
};

typedef void (*NodeFn)(const Node& node);

struct PinDef {
    const char* name;
    int32_t type;        // AGES_RIGVM_TYPE_* or _GENERIC
    int32_t direction;   // AGES_RIGVM_PIN_*
    uint32_t flags;
    uint32_t default_value[AGES_RIGVM_VALUE_WORDS];
};

struct NodeDef {
    const char* name;      // dotted, unique; type_id = ages_name_id(name)
    const char* category;
    uint32_t flags;        // AGES_RIGVM_NODE_*
    uint32_t state_size;   // bytes per slice, a multiple of 8
    const PinDef* pins;
    uint32_t pin_count;
    NodeFn fn;             // null for event nodes
};

struct NodeTable {
    const NodeDef* nodes;
    uint32_t count;
};

// Node tables. The library's table is their concatenation in this order.
NodeTable flow_nodes();       // epic/vm_flow.cpp
NodeTable math_nodes();       // epic/units_math.cpp
NodeTable sim_nodes();        // epic/units_sim.cpp
NodeTable ik_nodes();         // epic/units_ik.cpp
NodeTable hierarchy_nodes();  // src/nodes_hierarchy.cpp
NodeTable query_nodes();      // src/nodes_query.cpp

// epic/vm.cpp. Runs the entry for `event` (and name_id for named entries).
// AGES_OK, AGES_ERR_NOT_FOUND (no such entry), AGES_ERR_RIGVM_LIMIT.
// `table` maps Execution::functions indices to node definitions.
ages_result execute(Execution& ex, const NodeDef* const* table, int32_t event, uint32_t name_id);

// The 32-bit pattern of a float, for PinDef default values.
#define AGES_RIGVM_F(x) __builtin_bit_cast(uint32_t, static_cast<float>(x))

}  // namespace rigvm
}  // namespace ages

#endif
