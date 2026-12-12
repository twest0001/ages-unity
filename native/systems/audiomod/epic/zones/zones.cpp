// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeSubsystem.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeListener.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AudioGameplayVolumeMutator.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/AttenuationVolumeComponent.cpp
//           Engine/Plugins/AudioGameplayVolume/Source/AudioGameplayVolume/Private/FilterVolumeComponent.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes from 5.9.0:
//  - Proxies and mutator objects become one POD zone record with a payload bit mask; containment is our own.
//  - Wall-clock times become a per-world clock advanced by listener_update, and end times become durations.
//  - A source stores its interpolation in ages_am_source_state; the listener's changes are seen through a serial number.
//  - A source that leaves all zones fades with the world defaults (0.5 s), not with the left zone's times.
//  - No non-spatialised source flag; reverb and send values are only reported for the listener.
#include "epic/zones/zones.hpp"

namespace ages {
namespace am {
namespace {

float channel_target(const ZoneSettings& s, uint32_t channel)
{
    switch (channel) {
    case kInteriorVolume: return s.interior_volume;
    case kExteriorVolume: return s.exterior_volume;
    case kInteriorLpf: return s.interior_lpf;
    default: return s.exterior_lpf;
    }
}

float channel_time(const ZoneSettings& s, uint32_t channel)
{
    switch (channel) {
    case kInteriorVolume: return s.interior_time;
    case kExteriorVolume: return s.exterior_time;
    case kInteriorLpf: return s.interior_lpf_time;
    default: return s.exterior_lpf_time;
    }
}

float interpolate(double now, double start, float duration)
{
    if (now < start) return 0.0f;
    if (!(duration > 0.0f) || now >= start + duration) return 1.0f;
    const float t = static_cast<float>((now - start) / duration);
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

bool same_settings(const ZoneSettings& a, const ZoneSettings& b)
{
    if (a.world != b.world) return false;
    for (uint32_t c = 0; c < kZoneChannels; ++c)
        if (channel_target(a, c) != channel_target(b, c) || channel_time(a, c) != channel_time(b, c)) return false;
    return true;
}

/* FNV-1a over the values, to notice that a source's settings changed. */
uint32_t settings_hash(const ZoneSettings& s)
{
    uint32_t h = 2166136261u;
    const auto add = [&h](uint32_t v) { h = (h ^ v) * 16777619u; };
    add(s.world);
    for (uint32_t c = 0; c < kZoneChannels; ++c) {
        const float values[2] = {channel_target(s, c), channel_time(s, c)};
        for (float value : values) {
            uint32_t bits;
            __builtin_memcpy(&bits, &value, sizeof bits);
            add(bits);
        }
    }
    return h;
}

} // namespace

void zones_resolve(const ZoneRecord* zones, uint32_t count, const ages_vec3& position, const ages_vec3& up,
                   ZoneResolve& out)
{
    out = ZoneResolve{};
    out.settings = world_zone_settings();
    for (uint32_t i = 0; i < count; ++i) {
        const ZoneRecord& r = zones[i];
        if (!(r.zone.flags & AGES_AM_ZONE_FLAG_ENABLED) || !zone_contains(r, position, up)) continue;
        if (out.inside_count < AGES_AM_MAX_INSIDE_IDS) out.inside_ids[out.inside_count] = r.zone.id;
        ++out.inside_count;
        for (uint32_t k = 0; k < kZoneKinds; ++k)
            if ((r.zone.payload & (1u << k)) && (!out.top[k] || r.zone.priority >= out.top[k]->zone.priority))
                out.top[k] = &r;
    }
    /* As in 5.9, any applying zone replaces the world settings. */
    for (uint32_t k = 0; k < kZoneKinds; ++k)
        if (out.top[k]) out.settings.world = 0;
    if (const ZoneRecord* v = out.top[0]) {
        out.settings.exterior_volume = v->zone.exterior_volume;
        out.settings.exterior_time = v->zone.exterior_time;
        out.settings.interior_volume = v->zone.interior_volume;
        out.settings.interior_time = v->zone.interior_time;
    }
    if (const ZoneRecord* f = out.top[1]) {
        out.settings.exterior_lpf = f->zone.exterior_lpf;
        out.settings.exterior_lpf_time = f->zone.exterior_lpf_time;
        out.settings.interior_lpf = f->zone.interior_lpf;
        out.settings.interior_lpf_time = f->zone.interior_lpf_time;
    }
}

float listener_zones_current(const ListenerZones& l, uint32_t channel)
{
    return lerp(l.from[channel], channel_target(l.settings, channel),
                interpolate(l.time, l.start, l.duration[channel]));
}

void listener_zones_update(ListenerZones& l, const ZoneSettings& settings, double dt)
{
    l.time += dt;
    if (same_settings(l.settings, settings)) return;
    float current[kZoneChannels];
    for (uint32_t c = 0; c < kZoneChannels; ++c) current[c] = listener_zones_current(l, c);
    /* Going back to the world settings fades with the times of the zone left. */
    const ZoneSettings& times = settings.world ? l.settings : settings;
    for (uint32_t c = 0; c < kZoneChannels; ++c) {
        l.duration[c] = channel_time(times, c);
        l.from[c] = current[c];
    }
    l.start = l.time;
    l.settings = settings;
    ++l.serial;
}

void source_zones_update(const ListenerZones& listener, const ZoneRecord* zones, uint32_t count,
                         const ages_vec3& position, const ages_vec3& up, ages_am_source_state& state)
{
    ZoneResolve here;
    zones_resolve(zones, count, position, up, here);
    const uint32_t hash = settings_hash(here.settings);
    const uint32_t serial = listener.serial & 0x7FFFFFFFu;
    const bool first = !(state.flags & 1u);
    if (first) {
        state.gain = 1.0f;
        state.lpf = kMaxFilterHz;
        state.start_time = listener.start;
    }
    const bool own_change = !first && state.zone_hash != hash;
    if (own_change) state.start_time = listener.time;
    if (first || own_change || (state.flags >> 1) != serial) {
        state.from_gain = state.gain;
        state.from_lpf = state.lpf;
    }
    state.zone_hash = hash;
    state.flags = (serial << 1) | 1u;

    /* A zone at the source that also contains the listener does not occlude. */
    bool shares_volume = false, shares_filter = false;
    for (uint32_t i = 0; i < count; ++i) {
        const ZoneRecord& r = zones[i];
        if (!(r.zone.flags & AGES_AM_ZONE_FLAG_ENABLED) || !zone_contains(r, position, up)) continue;
        const bool volume = here.top[0] && (r.zone.payload & AGES_AM_ZONE_VOLUME) &&
                            r.zone.priority == here.top[0]->zone.priority;
        const bool filter = here.top[1] && (r.zone.payload & AGES_AM_ZONE_FILTER) &&
                            r.zone.priority == here.top[1]->zone.priority;
        if (!(volume || filter) || !listener.has_position || !zone_contains(r, listener.position, up)) continue;
        shares_volume = shares_volume || volume;
        shares_filter = shares_filter || filter;
    }

    /* The source's own interpolation wins when its change is the newer one. */
    float interp[kZoneChannels];
    const bool own = state.start_time > listener.start;
    for (uint32_t c = 0; c < kZoneChannels; ++c)
        interp[c] = own ? interpolate(listener.time, state.start_time, channel_time(here.settings, c))
                        : interpolate(listener.time, listener.start, listener.duration[c]);

    float gain = state.from_gain;
    if (shares_volume) {
        gain = lerp(gain, 1.0f, interp[kInteriorVolume]);
    } else if (here.settings.world) {
        gain = lerp(gain, listener.settings.exterior_volume, interp[kExteriorVolume]);
    } else {
        const float source_side = lerp(gain, here.settings.interior_volume, interp[kInteriorVolume]);
        const float listener_side = lerp(gain, listener.settings.exterior_volume, interp[kExteriorVolume]);
        gain = source_side * listener_side;
    }

    float lpf = state.from_lpf;
    if (shares_filter) {
        lpf = lerp(lpf, kMaxFilterHz, interp[kInteriorLpf]);
    } else if (here.settings.world) {
        lpf = lerp(lpf, listener.settings.exterior_lpf, interp[kExteriorLpf]);
    } else {
        const float source_side = lerp(lpf, here.settings.interior_lpf, interp[kInteriorLpf]);
        const float listener_side = lerp(lpf, listener.settings.exterior_lpf, interp[kExteriorLpf]);
        lpf = source_side < listener_side ? source_side : listener_side;
    }
    state.gain = gain;
    state.lpf = lpf;
}

} // namespace am
} // namespace ages
