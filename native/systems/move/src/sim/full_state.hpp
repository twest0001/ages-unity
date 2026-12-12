// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The one place that picks the full-state definition: the ported one in
// epic/sim/sim_state.hpp, or the runtime's placeholder until it exists.
#ifndef AGES_MOVE_FULL_STATE_HPP
#define AGES_MOVE_FULL_STATE_HPP

#include "src/sim/sim_api.hpp"

#if __has_include("epic/sim/sim_state.hpp")
#include "epic/sim/sim_state.hpp"
#else
#include "src/sim/sim_state.hpp"
#define AGES_MOVE_STUB_SIM 1
#endif

static_assert(__is_trivially_copyable(ages::move::sim::FullState), "the full state is a POD");

#endif
