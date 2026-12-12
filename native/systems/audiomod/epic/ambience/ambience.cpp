// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeColor.cpp
//           Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundScapePalette.cpp
//           Engine/Plugins/Runtime/Soundscape/Source/SoundScape/Private/SoundscapeSubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Active colour and palette objects become LayerState and VoiceState records; audio components become commands to the host.
//  - World timers become countdowns advanced by ambience_update; a layer runs at most once per call.
//  - The library counts the duration limit and sends the FADE_OUT itself.
//  - FMath randoms are one seeded ages::Rng per world. The up axis comes from ages_space instead of Z.
//  - Point density counts tagged points within a radius instead of using the subsystem's hash cells, and is tested before a trace instead of at its hit point.
#include "epic/ambience/ambience.hpp"

#include <math.h>

namespace ages {
namespace am {
namespace {

float random_range(Rng& rng, float lo, float hi) { return lo + (hi - lo) * rng.next_float(); }

ages_vec3 add_scaled(const ages_vec3& a, const ages_vec3& b, float s)
{
    return ages_vec3{a.x + b.x * s, a.y + b.y * s, a.z + b.z * s};
}

ages_vec3 normalized(const ages_vec3& v)
{
    const float length = sqrtf(dot3(v, v));
    return length > 1.e-6f ? ages_vec3{v.x / length, v.y / length, v.z / length} : ages_vec3{0.0f, 0.0f, 0.0f};
}

const ages_am_layer* find_layer(const Bank& bank, uint32_t id)
{
    for (const ages_am_layer& layer : bank.layers)
        if (layer.id == id) return &layer;
    return nullptr;
}

bool queue(AmbienceState& a, const ages_am_command& command)
{
    return a.commands.size() < kMaxAmbienceCommands && a.commands.push(command);
}

void fade_out(AmbienceState& a, VoiceState& voice, float fade_time)
{
    ages_am_command c = {};
    c.type = AGES_AM_CMD_FADE_OUT;
    c.voice_id = voice.id;
    c.palette_id = voice.palette_id;
    c.layer_id = voice.layer_id;
    c.fade_time = fade_time;
    if (queue(a, c)) voice.flags |= kVoiceFading; /* otherwise tried again later */
}

bool dense_enough(const AmbienceState& a, const ages_am_layer& layer, const ages_vec3& position,
                  float units_per_meter)
{
    if (!(layer.flags & AGES_AM_LAYER_FILTER_POINTS)) return true;
    const float radius = layer.point_radius * units_per_meter;
    uint32_t found = 0;
    for (const AmbiencePoint& point : a.points) {
        if (found >= layer.min_points) break;
        if (point.tag != layer.point_tag) continue;
        const ages_vec3 d = add_scaled(point.position, position, -1.0f);
        if (dot3(d, d) <= radius * radius) ++found;
    }
    return found >= layer.min_points;
}

ages_vec3 spawn_position(AmbienceState& a, const ages_am_layer& layer, const ages_space& space,
                         const ages_am_listener& listener, float units_per_meter)
{
    const float distance = random_range(a.rng, layer.distance_min, layer.distance_max) * units_per_meter;
    float angle = random_range(a.rng, layer.angle_min, layer.angle_max);
    if (a.rng.next_below(2) != 0) angle = -angle;

    /* Forward turned around the listener's up. */
    const ages_vec3 axis = normalized(listener.up);
    const ages_vec3 forward = normalized(listener.forward);
    const float c = cosf(angle), s = sinf(angle);
    const ages_vec3 side = cross3(axis, forward);
    ages_vec3 direction{forward.x * c, forward.y * c, forward.z * c};
    direction = add_scaled(direction, side, s);
    direction = add_scaled(direction, axis, dot3(axis, forward) * (1.0f - c));

    /* The height component is replaced by a random one. */
    const ages_vec3 up = space.up;
    direction = add_scaled(direction, up, random_range(a.rng, -1.0f, 1.0f) - dot3(direction, up));
    ages_vec3 position = add_scaled(listener.position, direction, distance);

    if (layer.flags & AGES_AM_LAYER_CLAMP_HEIGHT) {
        const float base = (layer.flags & AGES_AM_LAYER_HEIGHT_RELATIVE) ? dot3(listener.position, up) : 0.0f;
        const float lo = base + layer.height_min * units_per_meter;
        const float hi = base + layer.height_max * units_per_meter;
        const float height = dot3(position, up);
        const float clamped = height < lo ? lo : (height > hi ? hi : height);
        position = add_scaled(position, up, clamped - height);
    }
    return position;
}

void spawn(AmbienceState& a, const LayerState& state, const ages_am_layer& layer, const ages_space& space,
           const ages_am_listener& listener, float units_per_meter)
{
    const uint32_t flags = layer.flags;
    const bool first = (state.flags & kLayerFirstSpawn) != 0;

    ages_am_command c = {};
    c.type = AGES_AM_CMD_SPAWN;
    c.palette_id = state.palette_id;
    c.layer_id = layer.id;
    c.sound_id = layer.sound_id;
    c.volume = state.volume * layer.volume_base *
               ((flags & AGES_AM_LAYER_RANDOM_VOLUME) ? random_range(a.rng, layer.volume_min, layer.volume_max) : 1.0f);
    c.pitch = state.pitch * layer.pitch_base *
              ((flags & AGES_AM_LAYER_RANDOM_PITCH) ? random_range(a.rng, layer.pitch_min, layer.pitch_max) : 1.0f);
    float fade = (flags & AGES_AM_LAYER_FADE) ? random_range(a.rng, layer.fade_in_min, layer.fade_in_max) : 0.0f;
    if (first) fade = (flags & AGES_AM_LAYER_FADE_IN_RETRIGGER_ONLY) ? 0.0f : (fade > state.fade_in ? fade : state.fade_in);
    c.fade_time = fade;
    c.start_ratio = (flags & AGES_AM_LAYER_RANDOM_SEEK) ? a.rng.next_float() : 0.0f;
    c.position = spawn_position(a, layer, space, listener, units_per_meter);
    if (flags & AGES_AM_LAYER_ROTATE) {
        c.flags |= AGES_AM_CMD_FLAG_ROTATE;
        const float yaw = random_range(a.rng, layer.azimuth_min, layer.azimuth_max);
        const float pitch = random_range(a.rng, layer.altitude_min, layer.altitude_max);
        c.yaw = yaw > 0.0f ? yaw : 0.0f;
        c.pitch_angle = pitch > 0.0f ? pitch : 0.0f;
    }
    if (flags & AGES_AM_LAYER_BY_TRACE) {
        c.flags |= AGES_AM_CMD_FLAG_TRACE;
        c.trace_vector = layer.trace_vector;
        c.trace_distance = layer.trace_distance * units_per_meter;
    }
    if (!dense_enough(a, layer, c.position, units_per_meter)) return;

    VoiceState voice = {};
    voice.id = a.next_voice;
    voice.palette_id = state.palette_id;
    voice.layer_id = layer.id;
    voice.entry = state.entry;
    voice.position = c.position;
    voice.time_left = -1.0f;
    voice.stop_fade = state.fade_out;
    if (flags & AGES_AM_LAYER_LIMIT_DURATION) {
        const float limit = random_range(a.rng, layer.duration_min, layer.duration_max);
        const float out = random_range(a.rng, layer.fade_out_min, layer.fade_out_max);
        voice.time_left = limit > 0.0001f ? limit : 0.0001f;
        voice.limit_fade = out > 0.0001f ? out : 0.0001f;
        c.duration_limit = voice.time_left;
    }
    c.voice_id = voice.id;
    if (a.commands.size() >= kMaxAmbienceCommands || !a.voices.reserve(a.voices.size() + 1) || !queue(a, c)) return;
    a.voices.push(voice);
    ++a.next_voice;
}

void update_layer(AmbienceState& a, LayerState& state, const ages_am_layer& layer, const ages_space& space,
                  const ages_am_listener& listener)
{
    const float units_per_meter = space.meters_per_unit > 0.0f ? 1.0f / space.meters_per_unit : 1.0f;
    const bool cull = (layer.flags & AGES_AM_LAYER_CULL_DISTANCE) != 0;
    int32_t playing = 0;
    for (VoiceState& voice : a.voices) {
        if (voice.palette_id != state.palette_id || voice.entry != state.entry) continue;
        ++playing; /* a fading voice counts until the host reports its end */
        if (!cull || (voice.flags & kVoiceFading)) continue;
        ages_vec3 d = add_scaled(voice.position, listener.position, -1.0f);
        if (layer.flags & AGES_AM_LAYER_CULL_IGNORE_HEIGHT) d = add_scaled(d, space.up, -dot3(d, space.up));
        const float limit = layer.distance_max * units_per_meter * 1.01f;
        if (dot3(d, d) > limit * limit) fade_out(a, voice, layer.fade_out_min > 1.0f ? layer.fade_out_min : 1.0f);
    }

    if (layer.flags & AGES_AM_LAYER_RESPAWN) {
        const float delay = random_range(a.rng, layer.spawn_delay_min, layer.spawn_delay_max);
        state.timer = delay > 0.0001f ? delay : 0.0001f;
    } else {
        state.flags &= ~kLayerArmed;
    }

    if (layer.sound_id != 0 && playing < layer.max_voices && a.voices.size() < AGES_AM_MAX_VOICES)
        spawn(a, state, layer, space, listener, units_per_meter);
    state.flags &= ~kLayerFirstSpawn;
}

} // namespace

void ambience_tick(const Bank& bank, AmbienceState& a, const ages_space& space, const ages_am_listener& listener,
                   double dt)
{
    const float step = static_cast<float>(dt);
    for (VoiceState& voice : a.voices) {
        if (voice.time_left < 0.0f || (voice.flags & kVoiceFading)) continue;
        voice.time_left = voice.time_left > step ? voice.time_left - step : 0.0f;
        if (voice.time_left <= 0.0f) fade_out(a, voice, voice.limit_fade);
    }
    for (uint32_t i = 0; i < a.layers.size();) {
        LayerState& state = a.layers[i];
        const ages_am_layer* layer = find_layer(bank, state.layer_id);
        if (!layer) { /* the bank was replaced without it */
            a.layers.remove_at(i);
            continue;
        }
        if (state.flags & kLayerArmed) {
            state.timer -= step;
            if (state.timer <= 0.0f) update_layer(a, state, *layer, space, listener);
        }
        ++i;
    }
}

ages_result ambience_start(const Bank& bank, AmbienceState& a, const ages_am_palette& palette)
{
    uint32_t active = 0;
    for (uint32_t i = 0; i < a.layers.size(); ++i) {
        if (a.layers[i].palette_id == palette.id) return AGES_OK;
        bool counted = false;
        for (uint32_t j = 0; j < i; ++j) counted = counted || a.layers[j].palette_id == a.layers[i].palette_id;
        if (!counted) ++active;
    }
    if (active >= AGES_AM_MAX_PALETTES || palette.entry_count > kMaxAmbienceLayers - a.layers.size())
        return AGES_ERR_BUFFER_TOO_SMALL;
    if (!a.layers.reserve(a.layers.size() + palette.entry_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < palette.entry_count; ++i) {
        const ages_am_palette_entry& e = bank.palette_entries[palette.first_entry + i];
        const ages_am_layer& layer = bank.layers[e.layer];
        float delay = 0.0001f;
        if (layer.flags & AGES_AM_LAYER_DELAY_FIRST)
            delay = random_range(a.rng, layer.first_delay_min, layer.first_delay_max);
        a.layers.push(LayerState{palette.id, i, layer.id, kLayerArmed | kLayerFirstSpawn, delay, e.volume, e.pitch,
                                 e.fade_in, e.fade_out});
    }
    return AGES_OK;
}

ages_result ambience_stop(AmbienceState& a, uint32_t palette_id)
{
    const bool all = palette_id == AGES_AM_ALL;
    bool found = false;
    for (uint32_t i = 0; i < a.layers.size();) {
        if (all || a.layers[i].palette_id == palette_id) {
            a.layers.remove_at(i);
            found = true;
        } else {
            ++i;
        }
    }
    /* A spawn that was never delivered is dropped with its voice. */
    for (uint32_t i = 0; i < a.commands.size();) {
        const ages_am_command& c = a.commands[i];
        if (c.type != AGES_AM_CMD_SPAWN || !(all || c.palette_id == palette_id)) {
            ++i;
            continue;
        }
        for (uint32_t v = 0; v < a.voices.size(); ++v)
            if (a.voices[v].id == c.voice_id) {
                a.voices.remove_at(v);
                break;
            }
        a.commands.remove_at(i);
    }
    for (VoiceState& voice : a.voices)
        if ((all || voice.palette_id == palette_id) && !(voice.flags & kVoiceFading)) fade_out(a, voice, voice.stop_fade);
    return found || all ? AGES_OK : AGES_ERR_NOT_FOUND;
}

} // namespace am
} // namespace ages
