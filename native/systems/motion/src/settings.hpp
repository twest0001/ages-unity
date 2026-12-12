// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Settings structs of ages_motion_defs.h: defaults and reading a caller's copy.
#ifndef AGES_MOTION_SETTINGS_HPP
#define AGES_MOTION_SETTINGS_HPP

#include <string.h>

#include "ages/epic/ages_motion_defs.h"
#include "context.hpp"

namespace ages {
namespace motion {

// The 5.9 defaults in the context's units (settings_default writes the same).
void default_settings(const anim::Space& space, ages_inertializer_settings* out);
void default_settings(const anim::Space& space, ages_mm_character_settings* out);
void default_settings(const anim::Space& space, ages_orientation_warp_settings* out);
void default_settings(const anim::Space& space, ages_stride_warp_settings* out);
void default_settings(const anim::Space& space, ages_mm_schema_desc* out);
void default_settings(const anim::Space& space, ages_mm_database_desc* out);

// *out = the defaults, then the caller's struct over them: as many bytes as its
// own size field says (an older, shorter struct keeps the newer fields' defaults).
// Null `in` keeps the defaults.
template <class T>
ages_result read_settings(const anim::Space& space, const void* in, uint32_t version, T* out)
{
    default_settings(space, out);
    if (!in) return AGES_OK;
    uint32_t head[2];
    memcpy(head, in, sizeof head);
    if (head[0] < sizeof head || head[1] != version) return AGES_ERR_VERSION;
    memcpy(out, in, head[0] < sizeof(T) ? head[0] : sizeof(T));
    out->size = uint32_t(sizeof(T));
    out->version = version;
    return AGES_OK;
}

ages_result AGES_CALL settings_default(ages_plugin_ctx* ctx, int32_t kind, void* out);

}  // namespace motion
}  // namespace ages

#endif
