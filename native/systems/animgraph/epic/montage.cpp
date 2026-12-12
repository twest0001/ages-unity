// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimMontage.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From FAnimMontageInstance::Play, Stop, UpdateWeight, Advance, JumpToSectionName
// and SetNextSectionName, and the group handling of the anim instance. Changed:
// plain state instead of objects and delegates; blends are start + ease(alpha) *
// (goal - start); no branching points, marker sync,
// per-montage inertialization or custom curves; this file sends the montage's own
// events (the core sends those of the clips inside segments).
#include <string.h>

#include "../src/media_blob.hpp"
#include "ages/animcore/math.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr float kMinWeight = 0.00001f;
constexpr float kEndOffset = 0.00005f;
constexpr uint32_t kMaxSubSteps = 10;
constexpr uint32_t kMontageAnnouncedOut = 32;  // BLENDING_OUT already sent
constexpr uint32_t kFirstFrame = 64;           // events at the start position fire

uint32_t section_at(const MontageView& v, float position)
{
    uint32_t s = 0;
    while (s + 1 < v.h->section_count && position >= v.sections[s + 1].start_time) ++s;
    return s;
}

float section_end(const MontageView& v, uint32_t s)
{
    return s + 1 < v.h->section_count ? v.sections[s + 1].start_time : v.h->duration;
}

int32_t section_index(const MontageView& v, uint32_t name_id)
{
    for (uint32_t s = 0; s < v.h->section_count; ++s)
        if (v.sections[s].name_id == name_id) return int32_t(s);
    return -1;
}

float goal_of(const Montage& m) { return (m.flags & kMontageStopping) ? 0.0f : 1.0f; }

void set_weight(Montage& m)
{
    const float a = m.alpha >= 1.0f ? 1.0f : anim::ease(m.ease, m.alpha);
    m.weight = anim::saturate(anim::lerpf(m.start_weight, goal_of(m), a));
}

void begin_blend(Montage& m, float time, int32_t ease)
{
    m.start_weight = m.weight;
    m.blend_time = time;
    m.ease = ease;
    m.alpha = time > 0.0f ? 0.0f : 1.0f;
}

void stop(const MontageView& v, Montage& m, float blend_time, bool interrupt)
{
    if (interrupt) m.flags |= kMontageInterrupted;
    if (!(m.flags & kMontageStopping)) {
        m.flags |= kMontageStopping;
        begin_blend(m, blend_time, v.h->blend_out_ease);
    } else if (blend_time < m.blend_time * (1.0f - m.alpha)) {
        begin_blend(m, blend_time, m.ease);
    }
    set_weight(m);
}

void remove_at(MontageSet* set, uint32_t i)
{
    for (; i + 1 < set->count; ++i) set->items[i] = set->items[i + 1];
    memset(&set->items[--set->count], 0, sizeof(Montage));
}

// Events of the montage crossed by a move from a to b (either direction).
void send_events(const MontageView& v, const Montage& m, float a, float b, bool include_a, EventSink* events)
{
    if (!events || (m.flags & kMontageInterrupted)) return;
    auto crossed = [&](float t) {
        if (include_a && t == a) return true;
        return b >= a ? (t > a && t <= b) : (t < a && t >= b);
    };
    for (uint32_t i = 0; i < v.h->event_count; ++i) {
        const ages_clip_event& e = v.events[i];
        if (e.end_time > e.start_time) {
            const float enter = b >= a ? e.start_time : e.end_time;
            const float leave = b >= a ? e.end_time : e.start_time;
            if (crossed(enter))
                events->push(m.montage, e.name_id, e.kind, AGES_ANIM_EVENT_BEGIN, enter, m.weight, 0);
            if (crossed(leave))
                events->push(m.montage, e.name_id, e.kind, AGES_ANIM_EVENT_END, leave, m.weight, 0);
        } else if (crossed(e.start_time)) {
            events->push(m.montage, e.name_id, e.kind, AGES_ANIM_EVENT_INSTANT, e.start_time, m.weight, 0);
        }
    }
}

// Windows still open when a montage is cut off are closed.
void close_windows(const MontageView& v, const Montage& m, EventSink* events)
{
    if (!events) return;
    for (uint32_t i = 0; i < v.h->event_count; ++i) {
        const ages_clip_event& e = v.events[i];
        if (e.end_time > e.start_time && m.position > e.start_time && m.position < e.end_time)
            events->push(m.montage, e.name_id, e.kind, AGES_ANIM_EVENT_END, m.position, m.weight, 0);
    }
}

// The section that links to `section`, for playing backwards; -1 = none.
int32_t previous_section(const MontageView& v, const Montage& m, uint32_t section)
{
    for (uint32_t s = 0; s < v.h->section_count; ++s)
        if (m.next[s] == int32_t(section)) return int32_t(s);
    return -1;
}

void move_playhead(const MontageView& v, Montage& m, float dt, EventSink* events)
{
    float remaining = anim::absf(m.rate) * dt;
    const bool forward = m.rate >= 0.0f;
    for (uint32_t step = 0; step < kMaxSubSteps && remaining > 0.0f; ++step) {
        m.section = section_at(v, m.position);
        const float start = v.sections[m.section].start_time;
        const float end = section_end(v, m.section);
        const float distance = anim::maxf(0.0f, forward ? end - m.position : m.position - start);
        const int32_t next = forward ? int32_t(m.next[m.section]) : previous_section(v, m, m.section);

        if (next < 0 && !(m.flags & kMontageStopping) && !(v.h->flags & AGES_MONTAGE_NO_AUTO_BLEND_OUT)) {
            const float to_end = distance / anim::maxf(anim::absf(m.rate), 0.0001f);
            const bool custom = v.h->blend_out_trigger_time >= 0.0f;
            const float trigger = custom ? v.h->blend_out_trigger_time : v.h->blend_out_time;
            const float left = anim::maxf(0.0f, to_end - dt);  // after this step
            if (left <= anim::maxf(trigger, 0.0001f))
                stop(v, m, custom ? v.h->blend_out_time : anim::minf(left, v.h->blend_out_time), false);
        }

        const float move = anim::minf(remaining, distance);
        const float before = m.position;
        m.position = forward ? m.position + move : m.position - move;
        send_events(v, m, before, m.position, (m.flags & kFirstFrame) != 0, events);
        m.flags &= ~kFirstFrame;
        remaining -= move;
        if (move < distance) break;

        if (next >= 0) {
            const uint32_t n = uint32_t(next);
            m.position = forward ? v.sections[n].start_time : section_end(v, n) - kEndOffset;
            m.section = n;
            m.flags |= kFirstFrame;
        } else {
            m.position = forward ? anim::maxf(start, end - kEndOffset) : start;
            break;
        }
    }
    m.section = section_at(v, m.position);
}

// The clip and times a slot track plays for a move from `previous` to `position`.
bool segment_sample(const anim::Registry& registry, const MontageView& v, uint32_t track, float previous,
                    float position, ClipSample* out)
{
    for (uint32_t i = 0; i < v.h->segment_count; ++i) {
        const ages_montage_segment& s = v.segments[i];
        if (s.slot_track != track) continue;
        const float length = s.clip_end - s.clip_start;
        const float total = length / s.rate * float(s.loop_count);
        if (position < s.start_time || position > s.start_time + total + 0.0001f) continue;
        anim::ClipView clip;
        if (!registry.clip(s.clip, &clip)) return false;
        auto time_at = [&](float p, int32_t* loop) {
            const float local = anim::clampf((p - s.start_time) * s.rate, 0.0f, length * float(s.loop_count));
            int32_t n = int32_t(local / length);
            if (n >= int32_t(s.loop_count)) n = int32_t(s.loop_count) - 1;
            *loop = n;
            return s.clip_start + local - float(n) * length;
        };
        int32_t loop0 = 0, loop1 = 0;
        const float t0 = time_at(previous, &loop0);
        const float t1 = time_at(position, &loop1);
        *out = ClipSample();
        out->clip = s.clip;
        // Across a segment loop or a jump, motion restarts at the segment's start.
        out->t0 = loop0 == loop1 && previous >= s.start_time && previous <= position ? t0 : s.clip_start;
        out->t1 = t1;
        return true;
    }
    return false;
}

int32_t track_of(const MontageView& v, uint32_t slot_name_id)
{
    for (uint32_t t = 0; t < v.h->slot_track_count; ++t)
        if (v.slots[t] == slot_name_id) return int32_t(t);
    return -1;
}

}  // namespace

ages_result montage_command(const anim::Registry& registry, const ages_animgraph_montage_cmd& cmd,
                            MontageSet* set)
{
    if (!set || !anim::finitef(cmd.time) || !anim::finitef(cmd.rate) || !anim::finitef(cmd.blend_time))
        return AGES_ERR_INVALID_ARG;

    if (cmd.command == AGES_MONTAGE_CMD_PLAY) {
        const MontageView* v = find_montage(registry, cmd.montage);
        if (!v) return AGES_ERR_NOT_FOUND;
        int32_t from = 0;
        if (cmd.section) {
            from = section_index(*v, cmd.section);
            if (from < 0) return AGES_ERR_NOT_FOUND;
        }
        const float blend_in = cmd.blend_time >= 0.0f ? cmd.blend_time : v->h->blend_in_time;
        for (uint32_t i = 0; i < set->count; ++i) {
            const MontageView* other = find_montage(registry, set->items[i].montage);
            if (other && other->h->group_name_id == v->h->group_name_id) stop(*other, set->items[i], blend_in, true);
        }
        if (set->count >= AGES_ANIMGRAPH_MAX_MONTAGES) remove_at(set, 0);
        Montage& m = set->items[set->count++];
        memset(&m, 0, sizeof m);
        m.montage = cmd.montage;
        m.position = cmd.section ? v->sections[from].start_time : anim::clampf(cmd.time, 0.0f, v->h->duration);
        m.previous = m.position;
        m.rate = cmd.rate != 0.0f ? cmd.rate : 1.0f;
        m.flags = kMontageActive | kFirstFrame;
        for (uint32_t s = 0; s < AGES_ANIMGRAPH_MAX_SECTIONS; ++s)
            m.next[s] = s < v->h->section_count ? int8_t(v->sections[s].next_section) : int8_t(-1);
        m.section = section_at(*v, m.position);
        begin_blend(m, blend_in, v->h->blend_in_ease);
        set_weight(m);
        return AGES_OK;
    }

    bool found = false;
    for (uint32_t i = set->count; i-- > 0;) {
        Montage& m = set->items[i];
        if (cmd.montage && m.montage != cmd.montage) continue;
        const MontageView* v = find_montage(registry, m.montage);
        if (!v) continue;
        if (cmd.command == AGES_MONTAGE_CMD_STOP) {
            stop(*v, m, cmd.blend_time >= 0.0f ? cmd.blend_time : v->h->blend_out_time, true);
            found = true;
            continue;
        }
        if (m.flags & kMontageStopping) continue;
        switch (cmd.command) {
        case AGES_MONTAGE_CMD_PAUSE: m.flags |= kMontagePaused; break;
        case AGES_MONTAGE_CMD_RESUME: m.flags &= ~kMontagePaused; break;
        case AGES_MONTAGE_CMD_SET_RATE: m.rate = cmd.rate; break;
        case AGES_MONTAGE_CMD_SET_POSITION:
            m.position = m.previous = anim::clampf(cmd.time, 0.0f, v->h->duration);
            m.section = section_at(*v, m.position);
            break;
        case AGES_MONTAGE_CMD_JUMP_TO_SECTION: {
            const int32_t s = section_index(*v, cmd.section);
            if (s < 0) return AGES_ERR_NOT_FOUND;
            m.position = m.rate < 0.0f ? section_end(*v, uint32_t(s)) - kEndOffset : v->sections[s].start_time;
            m.previous = m.position;
            m.section = uint32_t(s);
            m.flags |= kFirstFrame;
            break;
        }
        case AGES_MONTAGE_CMD_SET_NEXT_SECTION: {
            const int32_t s = section_index(*v, cmd.section);
            const int32_t next = cmd.next_section ? section_index(*v, cmd.next_section) : -1;
            if (s < 0 || (cmd.next_section && next < 0)) return AGES_ERR_NOT_FOUND;
            m.next[s] = int8_t(next);
            break;
        }
        default: return AGES_ERR_INVALID_ARG;
        }
        return AGES_OK;  // the newest matching instance only
    }
    if (cmd.command < AGES_MONTAGE_CMD_PLAY || cmd.command > AGES_MONTAGE_CMD_SET_POSITION)
        return AGES_ERR_INVALID_ARG;
    return found ? AGES_OK : AGES_ERR_NOT_FOUND;
}

void montage_advance(const anim::Registry& registry, MontageSet* set, float dt, EventSink* events)
{
    for (uint32_t i = 0; i < set->count;) {
        Montage& m = set->items[i];
        const MontageView* v = find_montage(registry, m.montage);
        if (!v) {
            remove_at(set, i);
            continue;
        }
        if (!(m.flags & kMontageStarted)) {
            m.flags |= kMontageStarted;
            if (events)
                events->push(m.montage, v->sections[section_at(*v, m.position)].name_id,
                             AGES_AG_EVENT_MONTAGE_STARTED, AGES_ANIM_EVENT_INSTANT, m.position, 1.0f, 0);
        }
        if (m.alpha < 1.0f) m.alpha = m.blend_time > 0.0f ? anim::saturate(m.alpha + dt / m.blend_time) : 1.0f;
        set_weight(m);
        m.previous = m.position;
        if (!(m.flags & kMontagePaused)) move_playhead(*v, m, dt, events);
        set_weight(m);  // an auto blend-out may have started

        if ((m.flags & kMontageStopping) && !(m.flags & kMontageAnnouncedOut)) {
            m.flags |= kMontageAnnouncedOut;
            if (m.flags & kMontageInterrupted) close_windows(*v, m, events);
            if (events)
                events->push(m.montage, v->sections[m.section].name_id, AGES_AG_EVENT_MONTAGE_BLENDING_OUT,
                             AGES_ANIM_EVENT_INSTANT, m.position, m.weight, 0);
        }
        if ((m.flags & kMontageStopping) && m.alpha >= 1.0f) {
            if (events)
                events->push(m.montage, v->sections[m.section].name_id,
                             (m.flags & kMontageInterrupted) ? AGES_AG_EVENT_MONTAGE_INTERRUPTED
                                                             : AGES_AG_EVENT_MONTAGE_ENDED,
                             AGES_ANIM_EVENT_INSTANT, m.position, 0.0f, 0);
            remove_at(set, i);
            continue;
        }
        ++i;
    }
}

uint32_t montage_slot_clips(const anim::Registry& registry, const MontageSet& set, uint32_t slot_name_id,
                            ClipSample* out, uint32_t capacity, float* source_weight)
{
    float total = 0.0f;
    for (uint32_t i = 0; i < set.count && i < AGES_ANIMGRAPH_MAX_MONTAGES; ++i) {
        const MontageView* v = find_montage(registry, set.items[i].montage);
        if (v && track_of(*v, slot_name_id) >= 0) total += set.items[i].weight;
    }
    const float scale = total > 1.0f ? 1.0f / total : 1.0f;
    uint32_t n = 0;
    for (uint32_t i = 0; i < set.count && i < AGES_ANIMGRAPH_MAX_MONTAGES && n < capacity; ++i) {
        const Montage& m = set.items[i];
        if (!(m.weight > kMinWeight)) continue;
        const MontageView* v = find_montage(registry, m.montage);
        const int32_t track = v ? track_of(*v, slot_name_id) : -1;
        if (track < 0 || !segment_sample(registry, *v, uint32_t(track), m.previous, m.position, &out[n])) continue;
        out[n++].weight = m.weight * scale;
    }
    if (source_weight) *source_weight = anim::saturate(1.0f - total);
    return n;
}

ages_animgraph_montage_state montage_state(const anim::Registry& registry, const Montage& montage)
{
    ages_animgraph_montage_state out = {};
    out.montage = montage.montage;
    out.position = montage.position;
    out.rate = montage.rate;
    out.weight = montage.weight;
    const MontageView* v = find_montage(registry, montage.montage);
    if (v && montage.section < v->h->section_count) {
        out.section = v->sections[montage.section].name_id;
        const int32_t next = montage.next[montage.section];
        out.next_section = next >= 0 && uint32_t(next) < v->h->section_count ? v->sections[next].name_id : 0;
    }
    out.flags = ((montage.flags & kMontagePaused) ? AGES_MONTAGE_STATE_PAUSED : 0) |
                ((montage.flags & kMontageStopping) ? AGES_MONTAGE_STATE_BLENDING_OUT : 0);
    return out;
}

bool montage_slot_active(const anim::Registry& registry, const MontageSet& set, uint32_t slot_name_id)
{
    for (uint32_t i = 0; i < set.count && i < AGES_ANIMGRAPH_MAX_MONTAGES; ++i) {
        if (!(set.items[i].weight > kMinWeight)) continue;
        const MontageView* v = find_montage(registry, set.items[i].montage);
        if (v && track_of(*v, slot_name_id) >= 0) return true;
    }
    return false;
}

float montage_root_clips(const anim::Registry& registry, const MontageSet& set, ClipSample* out,
                         uint32_t capacity, uint32_t* out_count)
{
    float total = 0.0f;
    uint32_t n = 0;
    for (uint32_t i = 0; i < set.count && i < AGES_ANIMGRAPH_MAX_MONTAGES; ++i) {
        const Montage& m = set.items[i];
        const MontageView* v = find_montage(registry, m.montage);
        if (!v || !(v->h->flags & AGES_MONTAGE_ROOT_MOTION) || !(m.weight > kMinWeight)) continue;
        ClipSample sample;
        if (n >= capacity || !segment_sample(registry, *v, 0, m.previous, m.position, &sample)) continue;
        sample.weight = m.weight;
        out[n++] = sample;
        total += m.weight;
    }
    if (out_count) *out_count = n;
    return anim::saturate(total);
}

}  // namespace animgraph
}  // namespace ages
