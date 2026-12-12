// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The MAIN calls of the layered ambience: validation, points, command delivery
// and voice reports.
#include <string.h>

#include "epic/ambience/ambience.hpp"
#include "src/world.hpp"

namespace ages {
namespace am {
namespace {

bool finite3(const ages_vec3& v)
{
    return __builtin_isfinite(v.x) && __builtin_isfinite(v.y) && __builtin_isfinite(v.z);
}

VoiceState* find_voice(World& world, uint64_t id)
{
    for (VoiceState& voice : world.ambience.voices)
        if (voice.id == id) return &voice;
    return nullptr;
}

}  // namespace

namespace api {

ages_result AGES_CALL palette_start(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Bank* bank = bank_find(ctx, w->bank_id);
    if (!bank) return AGES_ERR_INTERNAL;
    for (const ages_am_palette& palette : bank->palettes)
        if (palette.id == palette_id) return ambience_start(*bank, w->ambience, palette);
    return AGES_ERR_NOT_FOUND;
}

ages_result AGES_CALL palette_stop(ages_plugin_ctx* ctx, ages_am_world world, uint32_t palette_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    return ambience_stop(w->ambience, palette_id);
}

ages_result AGES_CALL points_set(ages_plugin_ctx* ctx, ages_am_world world, uint32_t tag, const ages_vec3* positions,
                                 uint32_t count)
{
    if (!ctx || (count && !positions) || count > AGES_AM_MAX_POINTS) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i)
        if (!finite3(positions[i])) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;

    Array<AmbiencePoint>& points = w->ambience.points;
    uint32_t kept = 0;
    for (const AmbiencePoint& point : points)
        if (point.tag != tag) ++kept;
    if (count > AGES_AM_MAX_POINTS - kept) return AGES_ERR_BUFFER_TOO_SMALL;
    if (!points.reserve(kept + count)) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t out = 0;
    for (uint32_t i = 0; i < points.size(); ++i)
        if (points[i].tag != tag) points[out++] = points[i];
    points.resize(out);
    for (uint32_t i = 0; i < count; ++i) points.push(AmbiencePoint{tag, positions[i]});
    return AGES_OK;
}

ages_result AGES_CALL ambience_update(ages_plugin_ctx* ctx, ages_am_world world, double dt,
                                      const ages_am_listener* listener, ages_am_command* out_commands,
                                      uint32_t capacity, uint32_t* out_count)
{
    if (!ctx || !listener || !out_count || (capacity && !out_commands)) return AGES_ERR_INVALID_ARG;
    *out_count = 0;
    if (!(dt >= 0.0) || !__builtin_isfinite(dt) || !finite3(listener->position) || !finite3(listener->forward) ||
        !finite3(listener->up))
        return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const Bank* bank = bank_find(ctx, w->bank_id);
    if (!bank) return AGES_ERR_INTERNAL;

    ambience_tick(*bank, w->ambience, ctx->host.space(), *listener, dt);

    Array<ages_am_command>& queued = w->ambience.commands;
    const uint32_t n = queued.size() < capacity ? queued.size() : capacity;
    if (n) {
        memcpy(out_commands, queued.data(), size_t(n) * sizeof(ages_am_command));
        memmove(queued.data(), queued.data() + n, size_t(queued.size() - n) * sizeof(ages_am_command));
        queued.resize(queued.size() - n);
    }
    *out_count = n;
    return queued.empty() ? AGES_OK : AGES_ERR_BUFFER_TOO_SMALL;
}

ages_result AGES_CALL voice_ended(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    VoiceState* voice = find_voice(*w, voice_id);
    if (!voice) return AGES_ERR_NOT_FOUND;
    w->ambience.voices.remove_at(uint32_t(voice - w->ambience.voices.data()));
    return AGES_OK;
}

ages_result AGES_CALL voice_moved(ages_plugin_ctx* ctx, ages_am_world world, uint64_t voice_id,
                                  const ages_vec3* position)
{
    if (!ctx || !position || !finite3(*position)) return AGES_ERR_INVALID_ARG;
    World* w = world_find(ctx, world);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    VoiceState* voice = find_voice(*w, voice_id);
    if (!voice) return AGES_ERR_NOT_FOUND;
    voice->position = *position;
    return AGES_OK;
}

}  // namespace api
}  // namespace am
}  // namespace ages
