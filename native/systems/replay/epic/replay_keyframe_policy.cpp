// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/ReplayHelper.cpp (checkpoint scheduling, the
//           amortised checkpoint state machine, delta-checkpoint bookkeeping)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
//
// Changes: the interval is a field in microseconds, not a console variable; deltas are
// bounded by a periodic full keyframe instead of loading every delta from the start; the
// image is serialised directly (no actors, GUID cache or packets), so the states are
// classes, objects and despawned ids; the time budget became an item budget so that
// output does not depend on the clock.
#include "replay_keyframe_policy.hpp"

#include <string.h>

namespace ages {
namespace replay {

void KeyframePolicy::init(uint64_t interval, uint32_t every, bool allow_delta) {
    memset(this, 0, sizeof *this);
    interval_us = interval;
    full_every = !allow_delta ? 1u : every ? every : kKeyframeDefaultFullEvery;
    if (full_every > kKeyframeMaxFullEvery) full_every = kKeyframeMaxFullEvery;
}

void KeyframePolicy::request(bool full) {
    requested = 1;
    if (full) requested_full = 1;
}

bool KeyframePolicy::due(uint64_t time_us) const {
    return next_index == 0 || requested || time_us - last_time_us >= interval_us;
}

uint32_t KeyframePolicy::next_kind() const {
    return (next_index == 0 || requested_full || chain_length >= full_every) ? AGES_REPLAY_KEYF_FULL
                                                                            : AGES_REPLAY_KEYF_DELTA;
}

void KeyframePolicy::written(uint64_t time_us, uint32_t kind) {
    if (kind == AGES_REPLAY_KEYF_FULL) {
        base_full_index = next_index;
        chain_length = 1;
    } else {
        ++chain_length;
    }
    ++next_index;
    last_time_us = time_us;
    requested = requested_full = 0;
}

bool note_despawn(Image& img, uint32_t slot) {
    // Only objects the previous keyframe holds have to be listed as destroyed.
    if (!(img.slots[slot].flags & kSlotInKeyframe)) return true;
    return img.kf_despawned.push(slot);
}

void reset_keyframe_tracking(Image& img) {
    img.kf_despawned.b.clear();
    for (uint32_t i = 0; i < img.slots.count(); ++i) {
        Slot& s = img.slots[i];
        if (!(s.flags & kSlotLive)) continue;
        s.dirty_since_keyframe = 0;
        s.flags |= kSlotInKeyframe;
    }
}

enum : uint32_t { kPhaseObjects = 1, kPhaseDestroyed = 2, kPhaseDone = 3 };

static bool included(const Image& img, uint32_t slot, uint32_t kind) {
    return img.is_live(slot) && (kind == AGES_REPLAY_KEYF_FULL || img.slots[slot].dirty_since_keyframe);
}

ages_result KeyframeWriter::begin(const Image& img, uint32_t kind_, const ages_replay_keyframe_prefix& prefix,
                                  uint32_t segment_index, const char* segment_name, Buf& out) {
    kind = kind_;
    phase = kPhaseObjects;
    next = 0;
    ages_replay_keyframe_prefix p = prefix;
    p.kind = kind;
    bool ok = out.append(&p, sizeof p) && put_uleb(out, img.classes.count());
    for (uint32_t i = 0; ok && i < img.classes.count(); ++i) ok = put_class_payload(out, i, img.classes[i]);
    const char* name = segment_name ? segment_name : "";
    uint32_t count = 0;
    for (uint32_t i = 0; i < img.slots.count(); ++i)
        if (included(img, i, kind)) ++count;
    ok = ok && put_uleb(out, segment_index) && put_str(out, name, (uint32_t)strlen(name)) && put_uleb(out, count);
    return ok ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

ages_result KeyframeWriter::step(const Image& img, Buf& out, uint32_t max_items) {
    uint32_t spent = 0;
    while (phase == kPhaseObjects && spent < max_items) {
        if (next >= img.slots.count()) {
            phase = kPhaseDestroyed;
            next = 0;
            const uint32_t total = kind == AGES_REPLAY_KEYF_DELTA ? img.kf_despawned.count() : 0;
            if (!put_uleb(out, total)) return AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        const uint32_t i = next++;
        if (!included(img, i, kind)) continue;
        const Slot& s = img.slots[i];
        if (!put_spawn_payload(out, i, s) || !put_raw_state(out, img, i, s.written_mask)) return AGES_ERR_OUT_OF_MEMORY;
        ++spent;
    }
    while (phase == kPhaseDestroyed && spent < max_items) {
        if (kind != AGES_REPLAY_KEYF_DELTA || next >= img.kf_despawned.count()) {
            phase = kPhaseDone;
            break;
        }
        if (!put_uleb(out, img.kf_despawned[next++])) return AGES_ERR_OUT_OF_MEMORY;
        ++spent;
    }
    return AGES_OK;
}

bool KeyframeWriter::done() const { return phase == kPhaseDone; }

} // namespace replay
} // namespace ages
