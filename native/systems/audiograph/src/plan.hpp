// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The execution plan of one registered graph (DESIGN sections 4 and 6.2): which
// slots exist, what each node reads and writes, and the order nodes run in. Built on
// the control thread, then read-only; the audio thread uses it through instances.
#ifndef AGES_AG_PLAN_HPP
#define AGES_AG_PLAN_HPP

#include "ages/core/array.hpp"
#include "src/graph_blob.hpp"

namespace ages {
namespace ag {

// Who fills a slot.
constexpr uint32_t kSlotOutput = 0;   // an op output
constexpr uint32_t kSlotInput = 1;    // a graph input (commands)
constexpr uint32_t kSlotLiteral = 2;
constexpr uint32_t kSlotDefault = 3;  // an unbound op input's default
constexpr uint32_t kSlotDelayed = 4;  // a variable's delayed value

struct PlanSlot {
    int32_t type;
    uint32_t capacity;      // arrays: elements
    uint32_t kind;          // kSlot*
    uint32_t source;        // graph input index, variable index or node index
    uint64_t bits;          // initial scalar value (strings: table offset)
    const void* elements;   // initial array elements, or null
    uint32_t count;         // initial array count
    uint32_t string_length;
};

struct PlanNode {
    const OpDesc* op;
    uint64_t uid;
    uint32_t kind_id;
    uint32_t config_literal; // literal index or AGES_AG_NONE
    uint32_t first_input;    // into Plan::input_slots, op->input_count entries
    uint32_t first_output;   // into Plan::output_slots
    uint32_t output_count;   // pointer entries (var.set has one hidden one)
    uint64_t bound_inputs;   // OpCreate::bound_inputs
    int32_t var_role;        // kVar*
    uint32_t variable;       // variable index, or AGES_AG_NONE
    uint32_t holds;          // buffer holds this node may keep (0 or kNodeBufferHolds)
};

struct Plan {
    explicit Plan(Host h)
        : host(h), slots(h), nodes(h), input_slots(h), output_slots(h), order(h), graph_input_slots(h),
          graph_output_slots(h), delayed_slots(h), owned_triggers(h)
    {
    }
    Host host;
    uint32_t refs = 1; // control thread only
    uint8_t* owned_blob = nullptr;
    const uint8_t* blob = nullptr;
    uint64_t blob_size = 0;
    GraphView view{};

    Array<PlanSlot> slots;
    Array<PlanNode> nodes;
    Array<uint32_t> input_slots;
    Array<uint32_t> output_slots;       // AGES_AG_NONE = null pointer
    Array<uint32_t> order;              // node indices in execution order
    Array<uint32_t> graph_input_slots;  // per graph input
    Array<uint32_t> graph_output_slots; // per graph output
    Array<uint32_t> delayed_slots;      // per variable
    Array<uint32_t> owned_triggers;     // trigger slots the runtime advances after a block

    uint32_t play_input = AGES_AG_NONE;      // graph input with ROLE_PLAY
    uint32_t finished_output = AGES_AG_NONE; // graph output with ROLE_FINISHED
    uint32_t channel_output[AGES_AG_MAX_CHANNELS] = {};
    uint32_t channels = 0;
};

// Validate `data` and build the plan. The blob is copied unless `retain` and it is
// 8-byte aligned.
ages_result plan_create(const Host& host, const CatalogIndex& catalog, const void* data, uint64_t size, bool retain,
                        Plan** out);
void plan_add_ref(Plan* plan);
void plan_release(Plan* plan);

// The literal as an initial slot value.
void plan_literal_value(const Plan& plan, uint32_t literal, PlanSlot* slot);

} // namespace ag
} // namespace ages

#endif
