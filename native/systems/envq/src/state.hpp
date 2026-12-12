// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Hot-swap state (DESIGN section 7).
#ifndef AGES_ENVQ_STATE_HPP
#define AGES_ENVQ_STATE_HPP

#include "world.hpp"

namespace ages {
namespace envq {

ages_result envq_state_save(ages_plugin_ctx& ctx, const ages_writer* out);
// The context holds no world and the host has registered its templates again.
// On failure it is left without worlds.
ages_result envq_state_load(ages_plugin_ctx& ctx, const void* blob, uint64_t size);

}  // namespace envq
}  // namespace ages

#endif
