// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hot-swap and save-game state (docs/systems/phys/DESIGN.md section 7).
#ifndef AGES_PHYS_SRC_STATE_HPP
#define AGES_PHYS_SRC_STATE_HPP

#include "parallel.hpp"
#include "world.hpp"

namespace ages {
namespace phys {

// AGES_CAP_DETERMINISTIC waits for the Linux/Windows blob comparison (DESIGN decision 7, section 10.2).
constexpr uint64_t kCapabilities = AGES_CAP_BATCH_JOBS | AGES_CAP_DEBUG_SNAPSHOT | AGES_CAP_HOST_PARALLEL |
                                   AGES_CAP_STATE_SAVE;

void context_clear_worlds(Context& ctx);
ages_result state_save(Context& ctx, const ages_writer* out);
ages_result state_load(Context& ctx, const void* blob, uint64_t size);

}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_SRC_STATE_HPP
