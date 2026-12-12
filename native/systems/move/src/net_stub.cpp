// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// No-op net side until src/net/ exists (see net_api.hpp).
#include "src/net_api.hpp"

#if !__has_include("src/net/net_impl.hpp")

namespace ages {
namespace move {
namespace net {

ages_result pack_inputs(ages_plugin_ctx*, ages_move_character, uint32_t, const ages_view*, uint32_t*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result pack_state(ages_plugin_ctx*, ages_move_character, int64_t, int32_t, const ages_view*, uint32_t*)
{
    return AGES_ERR_UNSUPPORTED;
}
ages_result receive(ages_plugin_ctx*, ages_move_world, const ages_move_net_packet*, uint32_t, int64_t* out_resim_from)
{
    if (out_resim_from) *out_resim_from = AGES_MOVE_NO_TICK;
    return AGES_ERR_UNSUPPORTED;
}
ages_result resim_begin(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(world.id);
    return w ? rewind(ctx, *w, tick) : AGES_ERR_INVALID_HANDLE;
}

ages_result world_created(ages_plugin_ctx*, World&) { return AGES_OK; }
void world_destroyed(ages_plugin_ctx*, World&) {}
ages_result character_created(ages_plugin_ctx*, Character&) { return AGES_OK; }
void character_destroyed(ages_plugin_ctx*, Character&) {}
void tick_begin(ages_plugin_ctx*, World&) {}
void tick_end(ages_plugin_ctx*, World&) {}
void tick_events(Character&) {}
bool save(ages_plugin_ctx*, BlobWriter&) { return true; }
ages_result load(ages_plugin_ctx*, BlobReader&, uint32_t) { return AGES_OK; }

}  // namespace net
}  // namespace move
}  // namespace ages

#endif
