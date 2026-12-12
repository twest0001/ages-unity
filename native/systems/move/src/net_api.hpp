// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// What the runtime calls on the net side (milestone 3, src/net/). While
// src/net/net_impl.hpp does not exist, src/net_stub.cpp provides these as
// no-ops and the net entry points answer AGES_ERR_UNSUPPORTED. Adding
// src/net/net_impl.hpp switches the stub off, so add it in the same commit as
// definitions of every function here.
#ifndef AGES_MOVE_NET_API_HPP
#define AGES_MOVE_NET_API_HPP

#include "src/runtime.hpp"

namespace ages {
namespace move {
namespace net {

// The four table entries.
ages_result pack_inputs(ages_plugin_ctx* ctx, ages_move_character character, uint32_t count, const ages_view* out,
                        uint32_t* out_size);
ages_result pack_state(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, int32_t audience,
                       const ages_view* out, uint32_t* out_size);
ages_result receive(ages_plugin_ctx* ctx, ages_move_world world, const ages_move_net_packet* packets, uint32_t count,
                    int64_t* out_resim_from);
ages_result resim_begin(ages_plugin_ctx* ctx, ages_move_world world, int64_t tick);

// Per-object state (World::net, Character::net). All MAIN.
ages_result world_created(ages_plugin_ctx* ctx, World& w);
void world_destroyed(ages_plugin_ctx* ctx, World& w);
ages_result character_created(ages_plugin_ctx* ctx, Character& c);
void character_destroyed(ages_plugin_ctx* ctx, Character& c);

// Called by tick_begin after the runtime has filled each character's tick input
// and commands (an authority may replace c.tick_input from its remote input
// buffer; a re-simulation may inject corrections into c.start), and by tick_end
// after the states are committed.
void tick_begin(ages_plugin_ctx* ctx, World& w);
void tick_end(ages_plugin_ctx* ctx, World& w);

// Called by tick_end for each character before its events are written; the net
// side may add its own (AGES_MOVE_EVENT_CORRECTED).
void tick_events(Character& c);

// The MVNT chunk (not required). save() writes its own chunk or nothing;
// load() is called with the chunk open.
bool save(ages_plugin_ctx* ctx, BlobWriter& writer);
ages_result load(ages_plugin_ctx* ctx, BlobReader& reader, uint32_t chunk_version);

}  // namespace net
}  // namespace move
}  // namespace ages

#endif
