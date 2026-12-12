// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What track C implements (src/interact_*.cpp, epic/src/interact*, behavior*).
// stubs_interact.cpp stands in until then: delete it when the real definitions
// arrive.
#ifndef AGES_GPLAY_IFACE_INTERACT_HPP
#define AGES_GPLAY_IFACE_INTERACT_HPP

#include "src/module.hpp"

namespace ages {
namespace gplay {
namespace interact {

// Validates an AGIA or AGOD blob (4-byte aligned).
ages_result check_asset(const uint8_t* blob, uint64_t size);
// world.interact; destroy releases the assets its sessions use.
ages_result create(ages_plugin_ctx& ctx, World& world);
void destroy(ages_plugin_ctx& ctx, World& world);
// One GISN chunk per world whose world.interact is not null: save writes this
// world's data (the world id is already written), load reads exactly that.
bool save(const World& world, BlobWriter& w);
ages_result load(ages_plugin_ctx& ctx, World& world, BlobReader& r);

ages_result AGES_CALL session_begin(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_session_desc*,
                                    const ages_gplay_slot_snapshot*, uint32_t, ages_gplay_session*);
ages_result AGES_CALL session_release(ages_plugin_ctx*, ages_gplay_world, ages_gplay_session);
ages_result AGES_CALL sessions_post(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_session_event*, uint32_t);
ages_result AGES_CALL slots_post(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_slot_event*, uint32_t);
ages_result AGES_CALL tasks_post(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_task_event*, uint32_t);
ages_result AGES_CALL session_info(ages_plugin_ctx*, ages_gplay_world, ages_gplay_session, ages_gplay_session_info*);
ages_result AGES_CALL behavior_begin(ages_plugin_ctx*, ages_gplay_world, uint64_t, uint64_t, uint64_t,
                                     ages_gplay_behavior*);
ages_result AGES_CALL behavior_end(ages_plugin_ctx*, ages_gplay_world, ages_gplay_behavior);
ages_result AGES_CALL behavior_stop(ages_plugin_ctx*, ages_gplay_world, uint64_t, uint64_t);
ages_result AGES_CALL behaviors_list(ages_plugin_ctx*, ages_gplay_world, uint64_t, ages_gplay_behavior_info*, uint32_t,
                                     uint32_t*);

}  // namespace interact
}  // namespace gplay
}  // namespace ages

#endif
