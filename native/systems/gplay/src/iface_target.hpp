// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// What track B implements (src/target_*.cpp, epic/src/target*). stubs_target.cpp
// stands in until then: delete it when the real definitions arrive.
#ifndef AGES_GPLAY_IFACE_TARGET_HPP
#define AGES_GPLAY_IFACE_TARGET_HPP

#include "src/module.hpp"

namespace ages {
namespace gplay {
namespace target {

// Validates an AGTP blob (4-byte aligned).
ages_result check_asset(const uint8_t* blob, uint64_t size);
// world.target; destroy releases the assets its requests use. Both accept an
// empty module: create may leave world.target null.
ages_result create(ages_plugin_ctx& ctx, World& world);
void destroy(ages_plugin_ctx& ctx, World& world);
// One GTRQ chunk per world whose world.target is not null: save writes this
// world's data (the world id is already written), load reads exactly that,
// replaces what create made, and turns WAITING_HOST requests back into PENDING.
bool save(const World& world, BlobWriter& w);
ages_result load(ages_plugin_ctx& ctx, World& world, BlobReader& r);

ages_result AGES_CALL start(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_target_desc*,
                            ages_gplay_target_request*);
ages_result AGES_CALL release(ages_plugin_ctx*, ages_gplay_world, ages_gplay_target_request);
ages_result AGES_CALL count(ages_plugin_ctx*, ages_gplay_world, uint32_t*);
ages_result AGES_CALL step_range(ages_plugin_ctx*, ages_gplay_world, uint32_t, uint32_t, const ages_view*, uint32_t*);
ages_result AGES_CALL resolve(ages_plugin_ctx*, ages_gplay_world, const ages_gplay_target_reply*, uint32_t);
ages_result AGES_CALL info(ages_plugin_ctx*, ages_gplay_world, ages_gplay_target_request, ages_gplay_target_info*);
ages_result AGES_CALL results(ages_plugin_ctx*, ages_gplay_world, ages_gplay_target_request, ages_gplay_target_hit*,
                              uint32_t, uint32_t*);

}  // namespace target
}  // namespace gplay
}  // namespace ages

#endif
