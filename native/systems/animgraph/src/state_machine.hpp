// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State machines: transitions, conditions and the weights of the states being
// blended. Our own implementation of the semantics in ages_animgraph.h.
#ifndef AGES_ANIMGRAPH_STATE_MACHINE_HPP
#define AGES_ANIMGRAPH_STATE_MACHINE_HPP

#include <stdint.h>

#include "context.hpp"

namespace ages {
namespace animgraph {

// One instance's frame, as the update pass sees it.
struct FrameUpdate {
    Context& c;
    const GraphRuntime& g;
    Instance& in;
    float dt;
    bool advance;     // false: no time passes and no transition is taken
    uint8_t* marks;   // [node_count] scratch
    EventSink* events;
    ages_animgraph_inertialize_request* inertialize;  // may be null
    uint8_t consumed[AGES_ANIMGRAPH_MAX_PARAMS];      // triggers taken this frame
};

constexpr uint32_t kMaxStateWeights = AGES_ANIMGRAPH_MAX_ACTIVE_TRANSITIONS + 1;

struct StateWeight {
    uint32_t state;  // relative to the machine's first
    float weight;
};

// Enters the entry state when needed, takes transitions and advances the running
// blends. `was_relevant`: the machine's node had weight last frame.
void update_machine(FrameUpdate& u, uint32_t node, uint32_t machine, bool was_relevant);

// Eased progress of a running transition, 0..1.
float transition_alpha(const ActiveTransition& t);

// The states with a part in the pose and their weights (sum 1).
uint32_t machine_weights(const MachineState& m, StateWeight out[kMaxStateWeights]);

}  // namespace animgraph
}  // namespace ages

#endif
