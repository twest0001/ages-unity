// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Perception hot-swap state (DESIGN section 7): chunks ELIS (listeners and
// memory), ESGT (sight queries), EDLY (delayed stimuli, pending sense events)
// and EPEV (undrained events, time), each starting with the world handle.
// Fields are written one by one: no struct with padding goes into a blob.

#include <float.h>

#include "ages/ages_plugin.h"
#include "perception.hpp"

namespace ages {
namespace envq {

namespace {

constexpr uint32_t kListeners = AGES_FOURCC('E', 'L', 'I', 'S');
constexpr uint32_t kSight = AGES_FOURCC('E', 'S', 'G', 'T');
constexpr uint32_t kDelayed = AGES_FOURCC('E', 'D', 'L', 'Y');
constexpr uint32_t kEvents = AGES_FOURCC('E', 'P', 'E', 'V');
constexpr uint32_t kVersion = 1;

// These are written whole, so they must have no padding.
static_assert(sizeof(Stimulus) == 48, "Stimulus layout");
static_assert(sizeof(SightQuery) == 48, "SightQuery layout");

// Sticky-error reader.
struct In {
    BlobReader& r;
    ages_result result = AGES_OK;

    template <class T>
    bool get(T* out)
    {
        if (result == AGES_OK) result = r.get(out);
        return result == AGES_OK;
    }
    bool fail(ages_result why = AGES_ERR_CORRUPT_DATA)
    {
        if (result == AGES_OK) result = why;
        return false;
    }
    // A count whose elements take at least `min_size` bytes each.
    bool count(uint32_t* out, uint64_t min_size)
    {
        if (!get(out)) return false;
        return uint64_t(*out) * min_size <= r.remaining() || fail();
    }
};

bool get_stimulus(In& in, Stimulus* s)
{
    if (!in.get(s)) return false;
    return (s->type >= -1 && s->type < kSenseCount) || in.fail();
}

void put_memory(BlobWriter& w, const ListenerMemory& m)
{
    w.put(m.perceived.size());
    for (const PerceivedInfo& info : m.perceived) {
        w.put(info.entity);
        w.put(info.dominant_sense);
        w.put(uint32_t(info.hostile));
        w.put(uint32_t(info.friendly));
        for (const Stimulus& s : info.stimuli) w.put(s);
    }
    w.put(m.to_process.size());
    for (const PendingStimulus& p : m.to_process) {
        w.put(p.source);
        w.put(p.stimulus);
    }
}

bool get_memory(In& in, ListenerMemory& m)
{
    uint32_t n = 0;
    if (!in.count(&n, 20 + kSenseCount * sizeof(Stimulus))) return false;
    for (uint32_t i = 0; i < n; ++i) {
        PerceivedInfo info;
        uint32_t hostile = 0, friendly = 0;
        in.get(&info.entity);
        in.get(&info.dominant_sense);
        in.get(&hostile);
        in.get(&friendly);
        for (int32_t sense = 0; sense < kSenseCount; ++sense) {
            if (!get_stimulus(in, &info.stimuli[sense])) return false;
        }
        if (info.dominant_sense < -1 || info.dominant_sense >= kSenseCount) return in.fail();
        if (i && info.entity <= m.perceived[i - 1].entity) return in.fail();
        info.hostile = hostile != 0;
        info.friendly = friendly != 0;
        if (!m.perceived.push(info)) return in.fail(AGES_ERR_OUT_OF_MEMORY);
    }
    if (!in.count(&n, 8 + sizeof(Stimulus))) return false;
    for (uint32_t i = 0; i < n; ++i) {
        PendingStimulus p;
        in.get(&p.source);
        if (!get_stimulus(in, &p.stimulus) || p.stimulus.type < 0) return in.fail();
        if (!m.to_process.push(p)) return in.fail(AGES_ERR_OUT_OF_MEMORY);
    }
    return in.result == AGES_OK;
}

// Drop every listener and all queued data.
void reset(Perception& p)
{
    for (Listener* l : p.slots) p.host.destroy(l);
    p.slots.clear();
    p.listeners.clear();
    p.pool.clear();
    SightSense& s = p.sight;
    s.in_range.clear();
    s.out_of_range.clear();
    s.pending.clear();
    s.staged.clear();
    s.targets.clear();
    s.next_out_of_range = 0;
    s.out_of_range_dirty = 0;
    s.updates = 0;
    p.events_in.clear();
    p.delayed.clear();
    p.events_out.clear();
    p.now = 0.0;
    p.aging = 0.0f;
    p.in_update = 0;
    p.events_in_update = 0;
}

ages_result load_listeners(Perception& p, In& in)
{
    reset(p);
    const ages_result pool_result = p.pool.load(in.r);
    if (pool_result != AGES_OK) return pool_result;
    uint32_t n = 0;
    if (!in.count(&n, sizeof(ages_envq_listener_config))) return in.result;
    if (n != p.pool.size() || p.pool.slot_count() > AGES_ENVQ_MAX_LISTENERS) return AGES_ERR_CORRUPT_DATA;
    if (!p.slots.resize(p.pool.slot_count()) || !p.listeners.reserve(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < n; ++i) {
        uint64_t handle = 0;
        if (!in.get(&handle)) return in.result;
        if (!p.pool.valid(handle) || p.slots[HandlePool::index(handle)]) return AGES_ERR_CORRUPT_DATA;
        Listener* l = p.host.create<Listener>();
        if (!l) return AGES_ERR_OUT_OF_MEMORY;
        p.slots[HandlePool::index(handle)] = l;
        l->handle = handle;
        l->memory.init(p.host);
        l->memory.listener = handle;
        ages_envq_listener_config config = {};
        in.get(&l->body);
        in.get(&l->team);
        in.get(&l->has_view);
        in.get(&l->eye);
        in.get(&l->dir);
        in.get(&config);
        in.get(&l->memory.user);
        if (in.result != AGES_OK) return in.result;
        if (l->team > AGES_ENVQ_NO_TEAM) return AGES_ERR_CORRUPT_DATA;
        l->config = resolve_listener_config(config, p.world->space.units);
        apply_listener_config(*l);
        if (!get_memory(in, l->memory)) return in.result;
    }
    return p.rebuild_listener_list() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

bool get_query(In& in, const Perception& p, SightQuery* q)
{
    if (!in.get(q)) return false;
    return p.find_listener(q->listener) != nullptr || in.fail();
}

ages_result load_sight(Perception& p, In& in)
{
    SightSense& s = p.sight;
    in.get(&s.updates);
    in.get(&s.next_out_of_range);
    in.get(&s.out_of_range_dirty);
    uint32_t n = 0;
    if (!in.count(&n, sizeof(uint64_t))) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        uint64_t id = 0;
        if (!in.get(&id)) return in.result;
        if (i && id <= s.targets[i - 1]) return AGES_ERR_CORRUPT_DATA;
        if (!s.targets.push(id)) return AGES_ERR_OUT_OF_MEMORY;
    }
    Array<SightQuery>* lists[2] = {&s.in_range, &s.out_of_range};
    for (Array<SightQuery>* list : lists) {
        if (!in.count(&n, sizeof(SightQuery))) return in.result;
        for (uint32_t i = 0; i < n; ++i) {
            SightQuery q;
            if (!get_query(in, p, &q)) return in.result;
            if (!list->push(q)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    if (!in.count(&n, sizeof(SightQuery) + 28)) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        PendingSight pq;
        if (!in.get(&pq.query)) return in.result;
        in.get(&pq.target_pos);
        in.get(&pq.visit);
        in.get(&pq.in_range);
        in.get(&pq.dead);
        if (in.result != AGES_OK) return in.result;
        if (!pq.dead && !p.find_listener(pq.query.listener)) return AGES_ERR_CORRUPT_DATA;
        if (!s.pending.push(pq)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (!in.count(&n, 20 + sizeof(Stimulus))) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        SightStimulus st;
        in.get(&st.listener);
        in.get(&st.target);
        if (!get_stimulus(in, &st.stimulus)) return in.result;
        if (!in.get(&st.visit)) return in.result;
        if (!s.staged.push(st)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (s.next_out_of_range > s.out_of_range.size()) return AGES_ERR_CORRUPT_DATA;
    return in.result;
}

ages_result load_delayed(Perception& p, In& in)
{
    uint32_t n = 0;
    if (!in.count(&n, 24 + sizeof(Stimulus))) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        DelayedStimulus d;
        in.get(&d.timestamp);
        in.get(&d.listener);
        in.get(&d.source);
        if (!get_stimulus(in, &d.stimulus)) return in.result;
        if (!p.delayed.push(d)) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (!in.count(&n, sizeof(ages_envq_sense_event))) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        ages_envq_sense_event e = {};
        if (!in.get(&e)) return in.result;
        if (!p.events_in.push(e)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return in.result;
}

ages_result load_events(Perception& p, In& in)
{
    in.get(&p.now);
    in.get(&p.aging);
    in.get(&p.in_update);
    in.get(&p.events_in_update);
    uint32_t n = 0;
    if (!in.count(&n, sizeof(ages_envq_perception_event))) return in.result;
    for (uint32_t i = 0; i < n; ++i) {
        ages_envq_perception_event e = {};
        if (!in.get(&e)) return in.result;
        if (!p.events_out.push(e)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return in.result;
}

}  // namespace

bool perception_chunk_tag(uint32_t tag) { return tag == kListeners || tag == kSight || tag == kDelayed || tag == kEvents; }

ages_result perception_save(const World& world, BlobWriter& w)
{
    const Perception& p = *world_perception(world);
    const uint64_t id = world.self.id;

    w.begin_chunk(kListeners, kVersion);
    w.put(id);
    p.pool.save(w);
    w.put(p.listeners.size());
    for (const Listener* l : p.listeners) {
        w.put(l->handle);
        w.put(l->body);
        w.put(l->team);
        w.put(l->has_view);
        w.put(l->eye);
        w.put(l->dir);
        w.put(l->config);
        w.put(l->memory.user);
        put_memory(w, l->memory);
    }
    w.end_chunk();

    const SightSense& s = p.sight;
    w.begin_chunk(kSight, kVersion);
    w.put(id);
    w.put(s.updates);
    w.put(s.next_out_of_range);
    w.put(s.out_of_range_dirty);
    w.put(s.targets.size());
    for (uint64_t target : s.targets) w.put(target);
    w.put(s.in_range.size());
    for (const SightQuery& q : s.in_range) w.put(q);
    w.put(s.out_of_range.size());
    for (const SightQuery& q : s.out_of_range) w.put(q);
    w.put(s.pending.size());
    for (const PendingSight& pq : s.pending) {
        w.put(pq.query);
        w.put(pq.target_pos);
        w.put(pq.visit);
        w.put(pq.in_range);
        w.put(pq.dead);
    }
    w.put(s.staged.size());
    for (const SightStimulus& st : s.staged) {
        w.put(st.listener);
        w.put(st.target);
        w.put(st.stimulus);
        w.put(st.visit);
    }
    w.end_chunk();

    w.begin_chunk(kDelayed, kVersion);
    w.put(id);
    w.put(p.delayed.size());
    for (const DelayedStimulus& d : p.delayed) {
        w.put(d.timestamp);
        w.put(d.listener);
        w.put(d.source);
        w.put(d.stimulus);
    }
    w.put(p.events_in.size());
    for (const ages_envq_sense_event& e : p.events_in) w.put(e);
    w.end_chunk();

    w.begin_chunk(kEvents, kVersion);
    w.put(id);
    w.put(p.now);
    w.put(p.aging);
    w.put(p.in_update);
    w.put(p.events_in_update);
    w.put(p.events_out.size());
    for (const ages_envq_perception_event& e : p.events_out) w.put(e);
    w.end_chunk();

    return w.ok() ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

// The reader is just past the world handle. On any error the perception state is
// left empty.
ages_result perception_load_chunk(World& world, const ages_state_chunk& chunk, BlobReader& r)
{
    Perception& p = *world_perception(world);
    if (!perception_chunk_tag(chunk.tag)) return AGES_ERR_INVALID_ARG;
    if (chunk.version != kVersion) return AGES_ERR_VERSION;
    In in{r, AGES_OK};
    const ages_result result = chunk.tag == kListeners ? load_listeners(p, in)
        : chunk.tag == kSight                          ? load_sight(p, in)
        : chunk.tag == kDelayed                        ? load_delayed(p, in)
                                                       : load_events(p, in);
    if (result != AGES_OK) reset(p);
    return result;
}

}  // namespace envq
}  // namespace ages
