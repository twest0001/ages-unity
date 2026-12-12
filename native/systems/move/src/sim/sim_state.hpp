// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Placeholder full state for the stub simulation (src/sim/stub_sim.cpp). It is
// not used once epic/sim/sim_state.hpp exists (src/sim/full_state.hpp).
#ifndef AGES_MOVE_PLACEHOLDER_SIM_STATE_HPP
#define AGES_MOVE_PLACEHOLDER_SIM_STATE_HPP

#include "src/sim/sim_api.hpp"

namespace ages {
namespace move {
namespace sim {

constexpr uint32_t kSimStateVersion = 0x50000001u;  // placeholder: no real state uses it

struct FullState {
    ages_move_sync_state sync;
    ages_move_capsule capsule;
    uint32_t grounded;
    uint32_t _pad0;
};
static_assert(sizeof(FullState) == 136, "no padding");

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
