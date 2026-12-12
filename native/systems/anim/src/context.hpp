// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_anim internals: the library context and a player's saved data.
#ifndef AGES_ANIM_CONTEXT_HPP
#define AGES_ANIM_CONTEXT_HPP

#include "ages/ages_anim.h"
#include "ages/animcore/registry.hpp"
#include "ages/animcore/scratch.hpp"
#include "ages/animcore/space.hpp"
#include "ages/core/blob.hpp"
#include "ages/core/handle_pool.hpp"

namespace ages {
namespace anim {

constexpr uint32_t kSlotFresh = 1;   // not evaluated yet: events at its start time fire
constexpr uint32_t kSlotFading = 2;  // removed once its weight has blended out

// Written to the state chunk as is: no pointers, no padding.
struct Slot {
    ages_asset_id clip;  // 0 = empty
    float time, rate;
    float weight, start_weight, target_weight, blend_time, blend_elapsed;
    int32_t blend_kind;
    uint32_t flags;       // AGES_ANIM_PLAY_*
    uint32_t sync_group;
    uint32_t state;       // kSlot*
    uint32_t _pad0;
};
static_assert(sizeof(Slot) == 56, "state layout");

struct Layer {
    ages_asset_id mask;
    int32_t mode;
    float weight, start_weight, target_weight, blend_time, blend_elapsed;
    Slot slots[AGES_ANIM_MAX_LAYER_SLOTS];
};
static_assert(sizeof(Layer) == 32 + 4 * sizeof(Slot), "state layout");

struct Player {
    ages_asset_id skeleton;
    uint64_t user_data;
    uint32_t layer_count;
    uint32_t curve_count;
    uint32_t* curve_ids;  // [curve_count]
    Layer layers[AGES_ANIM_MAX_LAYERS];
};

}  // namespace anim
}  // namespace ages

struct ages_plugin_ctx {
    ages::Host host;
    ages::anim::Space space;
    ages::anim::Registry registry;
    ages::anim::Scratch scratch;
    ages::HandlePool pool;
    ages::Array<ages::anim::Player*> players;  // by slot index, null when free
};

namespace ages {
namespace anim {

inline Player* find_player(ages_plugin_ctx* ctx, ages_anim_player handle)
{
    if (!ctx->pool.valid(handle.id)) return nullptr;
    return ctx->players[HandlePool::index(handle.id)];
}

// players.cpp
ages_result AGES_CALL player_create(ages_plugin_ctx* ctx, const ages_anim_player_desc* desc, ages_anim_player* out);
ages_result AGES_CALL player_destroy(ages_plugin_ctx* ctx, ages_anim_player player);
ages_result AGES_CALL player_set_layer(ages_plugin_ctx* ctx, ages_anim_player player, uint32_t layer,
                             const ages_anim_layer_desc* desc);
ages_result AGES_CALL apply_commands(ages_plugin_ctx* ctx, const ages_anim_play_cmd* plays, uint32_t play_count,
                           const ages_anim_param_cmd* params, uint32_t param_count, uint32_t* out_failed);
ages_result AGES_CALL player_get_slots(ages_plugin_ctx* ctx, ages_anim_player player, uint32_t layer, ages_anim_slot_state* out,
                             uint32_t capacity, uint32_t* out_count);
void AGES_CALL evaluate_range(ages_plugin_ctx* ctx, const ages_anim_frame* frame, uint32_t begin, uint32_t end,
                    uint32_t worker_index);
// Players that reference the asset.
uint32_t asset_uses(const ages_plugin_ctx* ctx, ages_asset_id id);
void destroy_players(ages_plugin_ctx* ctx);  // all of them, and reset the handle pool
// Scratch big enough to evaluate a player of `bones` bones.
bool reserve_scratch(ages_plugin_ctx* ctx, uint32_t bones);

// state.cpp
ages_result AGES_CALL state_save(ages_plugin_ctx* ctx, const ages_writer* out);
ages_result AGES_CALL state_load(ages_plugin_ctx* ctx, const void* blob, uint64_t size);

}  // namespace anim
}  // namespace ages

#endif
