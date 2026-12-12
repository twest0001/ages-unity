// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/BlendStack/Source/Runtime/Private/AnimNode_BlendStack.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The players of one character, newest first, and how they cross-fade.
#ifndef AGES_MOTION_EPIC_BLEND_STACK_HPP
#define AGES_MOTION_EPIC_BLEND_STACK_HPP

#include <stdint.h>

#include "../blend_ease.hpp"

namespace ages {
namespace motion {
namespace blend {

constexpr uint32_t kMaxActiveBlends = 16;
constexpr uint32_t kMaxPlayers = kMaxActiveBlends + 2;

// Only 4-byte fields: players go into the state blob as they are.
struct Player {
    uint32_t database;  // index in the character's list
    uint32_t entry;     // database entry (the clip)
    uint32_t range;     // search-index range being played
    uint32_t mirrored;
    uint32_t looping;
    float time;       // clip time
    float play_rate;
    float blend_time;  // of its blend in
    float elapsed;     // of its blend in
};

struct Stack {
    Player players[kMaxPlayers];
    uint32_t count;
};

// Blend-in weight of one player over what is below it.
inline float blend_in_weight(const Player& p, int32_t ease)
{
    if (!(p.blend_time > 0.0f) || p.elapsed >= p.blend_time) return 1.0f;
    return blend_ease(p.elapsed / p.blend_time, ease);
}

// Puts `player` on top. The first player does not blend, and no blend outlasts
// what is left of a clip that stops (`previous_seconds_left`, < 0 = looping).
inline void push(Stack& s, Player player, float previous_seconds_left, uint32_t max_active_blends)
{
    if (s.count == 0) player.blend_time = 0.0f;
    if (previous_seconds_left >= 0.0f && previous_seconds_left < player.blend_time)
        player.blend_time = previous_seconds_left;
    player.elapsed = 0.0f;
    const uint32_t capacity = max_active_blends + 2;
    if (s.count >= capacity) s.count = capacity - 1;  // the oldest goes
    for (uint32_t i = s.count; i > 0; --i) s.players[i] = s.players[i - 1];
    s.players[0] = player;
    ++s.count;
}

// Drops the players hidden below a finished blend, and the ones over the limit.
inline void prune(Stack& s, uint32_t max_active_blends, int32_t ease)
{
    for (uint32_t i = 0; i < s.count; ++i)
        if (blend_in_weight(s.players[i], ease) >= 1.0f) {
            s.count = i + 1;
            break;
        }
    if (s.count > max_active_blends) s.count = max_active_blends;
}

}  // namespace blend
}  // namespace motion
}  // namespace ages

#endif
