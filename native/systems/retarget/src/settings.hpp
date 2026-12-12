// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Default solver and op settings (settings_default, and null settings pointers).
#ifndef AGES_RETARGET_SETTINGS_HPP
#define AGES_RETARGET_SETTINGS_HPP

#include "ages/animcore/space.hpp"
#include "ages/ages_retarget.h"

struct ages_plugin_ctx;

namespace ages {
namespace retarget {

// Room for the largest solver or op settings struct.
struct DefaultSettings {
    alignas(16) unsigned char bytes[256];
};

// `settings` if set, else the kind's defaults written to `scratch` (null for an
// unknown kind). op: an AGES_RETARGET_OP_* kind, else an AGES_IK_SOLVER_* kind.
const void* settings_or_default(const anim::Space& space, bool op, int32_t kind, const void* settings,
                                DefaultSettings* scratch);

ages_result AGES_CALL settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out);

}  // namespace retarget
}  // namespace ages

#endif
