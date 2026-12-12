// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Animation/AnimSync.cpp, AnimSequence.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// From FAnimSync::TickAssetPlayerInstances (leader election and order of ticking)
// and the marker phase of UAnimSequence (AdvanceMarkerPhaseAsLeader / AsFollower,
// GetMarkerIndicesForTime). Changed: a follower is placed at the leader's marker
// position directly instead of stepping through the markers the leader passed; no
// mirroring, exclusive leaders, transition roles or inertialization resync.
#include "ages/animcore/math.hpp"
#include "ages/animgraph/modules.hpp"

namespace ages {
namespace animgraph {
namespace {

constexpr uint32_t kMaxMarkerNames = 32;

struct Markers {
    const anim::ClipSyncMarker* items;
    uint32_t count;
    float scale;  // clip seconds -> player length units
};

struct Names {
    uint32_t id[kMaxMarkerNames];
    uint32_t count;
    bool has(uint32_t name) const
    {
        for (uint32_t i = 0; i < count; ++i)
            if (id[i] == name) return true;
        return false;
    }
};

struct Position {
    uint32_t previous, next;  // marker name ids, 0 = start / end of the clip
    float alpha;
};

struct Pair {
    uint32_t previous, next;
    float t0, t1;  // t1 > t0
};

Markers markers_of(const anim::Registry& registry, const SyncPlayer& p)
{
    anim::ClipView clip;
    if (!p.marker_clip || !registry.clip(p.marker_clip, &clip) || !(clip.duration > 0.0f)) return {nullptr, 0, 1.0f};
    return {clip.sync_markers, clip.sync_count, p.length / clip.duration};
}

float score(const SyncPlayer& p)
{
    if (p.role == AGES_AG_SYNC_LEADER) return 2.0f + p.weight;
    if (p.role == AGES_AG_SYNC_FOLLOWER) return -1.0f + p.weight;
    return p.weight;
}

// Names every marker-carrying player of the group has.
Names valid_names(const anim::Registry& registry, const SyncPlayer* players, uint32_t count)
{
    Names names = {};
    bool first = true;
    for (uint32_t i = 0; i < count; ++i) {
        const Markers m = markers_of(registry, players[i]);
        if (!m.count) continue;
        Names own = {};
        for (uint32_t k = 0; k < m.count && own.count < kMaxMarkerNames; ++k)
            if (!own.has(m.items[k].name_id)) own.id[own.count++] = m.items[k].name_id;
        if (first) {
            names = own;
            first = false;
            continue;
        }
        uint32_t kept = 0;
        for (uint32_t k = 0; k < names.count; ++k)
            if (own.has(names.id[k])) names.id[kept++] = names.id[k];
        names.count = kept;
    }
    return names;
}

// Calls fn for every span between neighbouring valid markers, including the span
// across the loop point, or the spans to the clip's ends.
template <class Fn>
bool for_each_pair(const Markers& m, const Names& names, float length, bool looping, Fn fn)
{
    uint32_t first = UINT32_MAX, last = UINT32_MAX;
    for (uint32_t i = 0; i < m.count; ++i) {
        if (!names.has(m.items[i].name_id)) continue;
        if (first == UINT32_MAX) first = i;
        if (last != UINT32_MAX)
            fn(Pair{m.items[last].name_id, m.items[i].name_id, m.items[last].time * m.scale,
                    m.items[i].time * m.scale});
        last = i;
    }
    if (first == UINT32_MAX) return false;
    const float tf = m.items[first].time * m.scale, tl = m.items[last].time * m.scale;
    const uint32_t nf = m.items[first].name_id, nl = m.items[last].name_id;
    if (looping) {
        fn(Pair{nl, nf, tl, tf + length});
    } else {
        fn(Pair{0, nf, 0.0f, tf});
        fn(Pair{nl, 0, tl, length});
    }
    return true;
}

bool position_at(const Markers& m, const Names& names, float time, float length, bool looping, Position* out)
{
    bool found = false;
    for_each_pair(m, names, length, looping, [&](const Pair& p) {
        float t = time;
        if (looping && t < p.t0) t += length;
        if (found || t < p.t0 || t > p.t1 || !(p.t1 > p.t0)) return;
        *out = {p.previous, p.next, (t - p.t0) / (p.t1 - p.t0)};
        found = true;
    });
    return found;
}

// The time with the same marker position, the first one at or after `from` in the
// direction of play.
bool time_of(const Markers& m, const Names& names, const Position& at, float from, float length, bool looping,
             bool forward, float* out)
{
    bool found = false;
    float best = 0.0f;
    for_each_pair(m, names, length, looping, [&](const Pair& p) {
        if (p.previous != at.previous || p.next != at.next) return;
        float t = anim::lerpf(p.t0, p.t1, at.alpha);
        if (looping && t >= length) t -= length;
        float distance = forward ? t - from : from - t;
        if (looping)
            distance -= length * __builtin_floorf(distance / length + 0.01f);
        else
            distance = anim::absf(distance);
        if (!found || distance < best) {
            found = true;
            best = distance;
            *out = t;
        }
    });
    return found;
}

int32_t loops_between(float from, float to, float delta, bool looping)
{
    if (!looping) return 0;
    if (delta > 0.0f && to < from) return 1;
    if (delta < 0.0f && to > from) return -1;
    return 0;
}

void tick_group(const anim::Registry& registry, SyncPlayer* players, uint32_t count, SyncGroup* memory,
                bool known, float dt)
{
    const Names names = valid_names(registry, players, count);
    SyncPlayer& leader = players[0];
    const Markers lead_markers = markers_of(registry, leader);

    // A new leader takes over where the group was.
    leader.time0 = anim::clampf(leader.time, 0.0f, leader.length);
    if (known && memory->leader_key != leader.key) {
        const Position stored = {memory->previous_marker, memory->next_marker, memory->marker_alpha};
        float t = 0.0f;
        if ((stored.previous || stored.next) &&
            time_of(lead_markers, names, stored, leader.time0, leader.length, leader.looping != 0, leader.rate >= 0.0f,
                    &t))
            leader.time0 = t;
        else if (!stored.previous && !stored.next)
            leader.time0 = anim::saturate(stored.alpha) * leader.length;
    }
    const float delta = leader.rate * dt;
    float t = leader.time0 + delta;
    leader.loops = 0;
    if (leader.looping) {
        const float turns = __builtin_floorf(t / leader.length);
        t -= turns * leader.length;
        leader.loops = int32_t(turns);
    }
    leader.time1 = anim::clampf(t, 0.0f, leader.length);

    Position at = {0, 0, leader.time1 / leader.length};
    const bool marked =
        position_at(lead_markers, names, leader.time1, leader.length, leader.looping != 0, &at);

    for (uint32_t i = 1; i < count; ++i) {
        SyncPlayer& p = players[i];
        p.time0 = anim::clampf(p.time, 0.0f, p.length);
        float time = 0.0f;
        const bool placed = marked && time_of(markers_of(registry, p), names, at, p.time0, p.length, p.looping != 0,
                                              delta >= 0.0f, &time);
        if (!placed) time = anim::saturate(leader.time1 / leader.length) * p.length;
        p.time1 = anim::clampf(time, 0.0f, p.length);
        p.loops = loops_between(p.time0, p.time1, delta, p.looping != 0);
    }

    memory->group = leader.group;
    memory->leader_key = leader.key;
    memory->previous_marker = marked ? at.previous : 0;
    memory->next_marker = marked ? at.next : 0;
    memory->marker_alpha = marked ? at.alpha : leader.time1 / leader.length;
    memory->_pad0 = 0;
}

}  // namespace

void sync_tick(const anim::Registry& registry, SyncPlayer* players, uint32_t player_count, SyncGroup* groups,
               float dt)
{
    // By group, then leader score, then key: deterministic.
    for (uint32_t i = 1; i < player_count; ++i) {
        const SyncPlayer p = players[i];
        uint32_t j = i;
        while (j > 0) {
            const SyncPlayer& q = players[j - 1];
            const bool before = p.group != q.group ? p.group < q.group
                                : score(p) != score(q) ? score(p) > score(q)
                                                       : p.key < q.key;
            if (!before) break;
            players[j] = q;
            --j;
        }
        players[j] = p;
    }

    // Forget groups with no player this frame.
    for (uint32_t g = 0; g < AGES_ANIMGRAPH_MAX_SYNC_GROUPS; ++g) {
        bool used = false;
        for (uint32_t i = 0; i < player_count && !used; ++i) used = players[i].group == groups[g].group;
        if (groups[g].group && !used) groups[g] = SyncGroup();
    }

    for (uint32_t begin = 0; begin < player_count;) {
        uint32_t end = begin + 1;
        while (end < player_count && players[end].group == players[begin].group) ++end;
        SyncGroup* memory = nullptr;
        bool known = false;
        for (uint32_t g = 0; g < AGES_ANIMGRAPH_MAX_SYNC_GROUPS && !known; ++g)
            if (groups[g].group == players[begin].group) {
                memory = &groups[g];
                known = true;
            }
        for (uint32_t g = 0; g < AGES_ANIMGRAPH_MAX_SYNC_GROUPS && !memory; ++g)
            if (!groups[g].group) memory = &groups[g];
        SyncGroup spare = {};  // more groups than the limit: no memory
        tick_group(registry, players + begin, end - begin, memory ? memory : &spare, known, dt);
        begin = end;
    }
}

}  // namespace animgraph
}  // namespace ages
