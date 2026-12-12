// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reading results: states, history, body poses and render transforms.
#include "src/runtime.hpp"

namespace ages {
namespace move {

namespace {

constexpr float kCorrectionHalfLife = 0.1f;  // seconds

// About 2^(-t / half_life), with only IEEE operations.
float decay(float seconds)
{
    const float x = 0.69314718f * seconds / kCorrectionHalfLife;
    return 1.0f / (1.0f + x * (1.0f + x * (0.48f + 0.235f * x)));
}

}  // namespace

HistorySlot* history_find(const Character& c, int64_t tick)
{
    if (tick < 0) return nullptr;
    HistorySlot& h = c.history[uint64_t(tick) % c.world->desc.history_capacity];
    return h.tick == tick ? &h : nullptr;
}

void reset_presentation(Character& c)
{
    ages_move_sync_state sync;
    sync_of(c.state, sync);
    c.prev_position = c.last_position = sync.position;
    c.prev_orientation = c.last_orientation = sync.orientation;
    c.correction_offset = ages_vec3{0.0f, 0.0f, 0.0f};
}

ages_result sync_states(ages_plugin_ctx* ctx, ages_move_world world, const ages_view* out)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    const World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    const uint32_t n = w->characters.size();
    if (!n) return AGES_OK;
    if (!out || !out->data || out->stride < sizeof(ages_move_sync_state)) return AGES_ERR_INVALID_ARG;
    if (out->count < n) return AGES_ERR_BUFFER_TOO_SMALL;
    for (uint32_t i = 0; i < n; ++i) {
        ages_move_sync_state s;
        sync_of(w->characters[i]->state, s);
        memcpy(static_cast<uint8_t*>(out->data) + uint64_t(i) * out->stride, &s, sizeof(s));
    }
    return AGES_OK;
}

ages_result history_read(ages_plugin_ctx* ctx, ages_move_character character, int64_t tick, ages_move_sync_state* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const Character* c = ctx->character(character.id);
    if (!c) return AGES_ERR_INVALID_HANDLE;
    const HistorySlot* h = history_find(*c, tick);
    if (!h) return AGES_ERR_NOT_FOUND;
    *out = h->end;
    return AGES_OK;
}

ages_result body_pose_at(ages_plugin_ctx* ctx, ages_move_world world, uint64_t body, int64_t tick,
                         ages_move_body_pose* out)
{
    if (!ctx || !out) return AGES_ERR_INVALID_ARG;
    const World* w = ctx->world(world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (tick < 0) return AGES_ERR_NOT_FOUND;
    const BodyHistory& h = *w->body_history[uint64_t(tick) % w->desc.history_capacity];
    if (h.tick != tick) return AGES_ERR_NOT_FOUND;
    uint32_t lo = 0, hi = h.poses.size();
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (h.poses[mid].body < body) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= h.poses.size() || h.poses[lo].body != body) return AGES_ERR_NOT_FOUND;
    *out = h.poses[lo];
    return AGES_OK;
}

ages_result present_range(ages_plugin_ctx* ctx, const ages_move_present_packet* packet, uint32_t begin, uint32_t end)
{
    if (!ctx || !packet) return AGES_ERR_INVALID_ARG;
    World* w = ctx->world(packet->world.id);
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (begin > end || end > w->characters.size() || !sim::is_finite(packet->alpha)
        || !sim::is_finite(packet->frame_seconds) || packet->frame_seconds < 0.0f)
        return AGES_ERR_INVALID_ARG;
    if (begin == end) return AGES_OK;
    const ages_view* out = packet->transforms;
    if (!out || !out->data || out->stride < sizeof(ages_transform) || out->count < end) return AGES_ERR_INVALID_ARG;
    const float alpha = sim::clamp(packet->alpha, 0.0f, 1.0f);
    const float k = decay(packet->frame_seconds);
    for (uint32_t i = begin; i < end; ++i) {
        Character& c = *w->characters[i];
        ages_transform t;
        memset(&t, 0, sizeof(t));
        t.pos = ages::dmath::add(ages::dmath::lerp(c.prev_position, c.last_position, alpha), c.correction_offset);
        ages_quat a = c.prev_orientation, b = c.last_orientation;
        const float sign = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -1.0f : 1.0f;
        t.rot = ages::dmath::quat_normalize(ages_quat{sim::lerp(a.x, b.x * sign, alpha), sim::lerp(a.y, b.y * sign, alpha),
                                                      sim::lerp(a.z, b.z * sign, alpha),
                                                      sim::lerp(a.w, b.w * sign, alpha)});
        t.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        memcpy(static_cast<uint8_t*>(out->data) + uint64_t(i) * out->stride, &t, sizeof(t));

        c.correction_offset = ages::dmath::scale(c.correction_offset, k);
        if (ages::dmath::length_sq(c.correction_offset) < 1.0e-10f) c.correction_offset = ages_vec3{0.0f, 0.0f, 0.0f};
    }
    return AGES_OK;
}

}  // namespace move
}  // namespace ages
