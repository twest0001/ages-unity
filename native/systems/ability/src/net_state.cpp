// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Replicated actor state (net_write_actor / net_read_actor / net_dirty_actors)
// and the ANET state chunk.
//
// Snapshot format, version 1: an AGES state blob with system "ability.net"
// (header with CRC), little-endian, one chunk each, in this order. Every
// snapshot is complete; a field not listed for an audience is not sent.
//
//   NHDR  u64 stamp (orders snapshots of one actor), u64 actor net id,
//         i32 audience (AGES_AB_AUDIENCE_*), u32 0, f32 level, u32 0
//   NATR  u32 n, n x { u32 attribute, f32 base, f32 current }
//           OWNER: replicated and owner-only attributes; PROXY: replicated
//   NTAG  u32 n, n x { u32 tag, i32 count }
//           OWNER: loose counts without the activation-owned ones the client
//           adds itself; PROXY: every explicit count (effects included)
//   NCUE  u32 n, n x { u32 cue tag, i32 count }
//   NGRN  OWNER: u32 n, n x { u64 grant net id, u64 def, f32 level, i32 input,
//         u32 flags, u32 0, ages_tag_set dynamic tags }
//   NEFF  OWNER: u32 n, n x { u64 server effect handle, effect record
//         (effects_net_write) }
//   NACK  OWNER: 32 x { i16 key, i16 base }, the accepted-key ring
//
// The reader applies a snapshot in one operation with attribute recomputing
// held: server effects first (so cues pass over without a second OnActive),
// then grants, tags, cues and base values, then the acknowledged keys, which
// remove the predicted copies. One recompute follows.
#include "abilities_iface.hpp"
#include "iface_abilities.hpp"
#include "iface_cues.hpp"
#include "iface_effects.hpp"
#include "net.hpp"

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kHeader = AGES_FOURCC('N', 'H', 'D', 'R');
constexpr uint32_t kAttrs = AGES_FOURCC('N', 'A', 'T', 'R');
constexpr uint32_t kTags = AGES_FOURCC('N', 'T', 'A', 'G');
constexpr uint32_t kCues = AGES_FOURCC('N', 'C', 'U', 'E');
constexpr uint32_t kGrants = AGES_FOURCC('N', 'G', 'R', 'N');
constexpr uint32_t kEffects = AGES_FOURCC('N', 'E', 'F', 'F');
constexpr uint32_t kAcks = AGES_FOURCC('N', 'A', 'C', 'K');
constexpr uint32_t kNetState = AGES_FOURCC('A', 'N', 'E', 'T');
constexpr uint32_t kVersion = 1;
constexpr const char* kSystem = "ability.net";
constexpr int32_t kMaxCount = 1024;  // per tag or cue

struct Header {
    uint64_t stamp;
    uint64_t net_id;
    int32_t audience;
    uint32_t _pad0;
    float level;
    uint32_t _pad1;
};
struct Attr {
    uint32_t id;
    float base, current;
};
struct GrantRecord {
    uint64_t net_id;
    uint64_t def;
    float level;
    int32_t input_id;
    uint32_t flags;
    uint32_t _pad0;
    ages_tag_set dynamic_tags;
};
struct Ack {
    int16_t current, base;
};

constexpr uint32_t kGrantNetFlags = AGES_AB_GRANT_ACTIVATE_ONCE | AGES_AB_GRANT_PENDING_REMOVE;

Actor* actor_at(const World& w, uint32_t dense)
{
    const uint32_t i = w.actor_ids.index_at(dense);
    return i < w.actors.size() ? w.actors[i] : nullptr;
}

const ages_ab_attr_def* schema_attrs(const Actor& a, uint32_t* count)
{
    const ages_ab_schema* s = reinterpret_cast<const ages_ab_schema*>(a.schema->blob);
    *count = s->attributes.count;
    return reinterpret_cast<const ages_ab_attr_def*>(a.schema->blob + s->attributes.offset);
}

void bump(Array<TagCount>& counts, uint32_t tag, int32_t delta)
{
    for (TagCount& c : counts)
        if (c.tag == tag) {
            c.count += delta;
            return;
        }
}

/* ---- write ---------------------------------------------------------------- */

void write_tags(const World& w, const Actor& a, int32_t audience, BlobWriter& out)
{
    Array<TagCount> counts(w.ctx->host, AGES_MEM_TEMP);
    if (audience == AGES_AB_AUDIENCE_PROXY) {
        const tags::Span all = a.tags.explicit_tags();
        for (uint32_t i = 0; i < all.count; ++i)
            counts.push(TagCount{all.ids[i], a.tags.explicit_count(all.ids[i])});
    } else {
        counts.append(a.loose.data(), a.loose.size());
        // The owner's own copy of an activation adds these.
        for (const Activation& act : a.activations) {
            const Grant* g = nullptr;
            for (const Grant& candidate : a.grants)
                if (candidate.handle == act.grant) g = &candidate;
            if (!g) continue;
            const int32_t policy = net_exec_policy(*g);
            if (policy != kNetPredicted && policy != kNetServerInitiated) continue;
            for (uint32_t i = 0; i < act.owned_count; ++i) bump(counts, act.tags[i], -1);
        }
    }
    uint32_t n = 0;
    for (const TagCount& c : counts)
        if (c.count > 0) ++n;
    out.begin_chunk(kTags, kVersion, AGES_CHUNK_REQUIRED);
    out.put(n);
    for (const TagCount& c : counts)
        if (c.count > 0) {
            out.put(c.tag);
            out.put(c.count);
        }
    out.end_chunk();
}

bool write_snapshot(const World& w, const Actor& a, int32_t audience, BlobWriter& out)
{
    const bool owner = audience == AGES_AB_AUDIENCE_OWNER;
    Header h = {};
    h.stamp = net_stamp(w) > a.net_seq ? net_stamp(w) : a.net_seq;
    h.net_id = a.net_id;
    h.audience = audience;
    h.level = a.level;
    out.begin_chunk(kHeader, kVersion, AGES_CHUNK_REQUIRED);
    out.put(h);
    out.end_chunk();

    uint32_t columns = 0;
    const ages_ab_attr_def* defs = schema_attrs(a, &columns);
    const uint32_t wanted = owner ? AGES_AB_ATTR_REPLICATED | AGES_AB_ATTR_OWNER_ONLY : AGES_AB_ATTR_REPLICATED;
    uint32_t n = 0;
    for (uint32_t i = 0; i < columns && i < a.base.size(); ++i)
        if (defs[i].flags & wanted) ++n;
    out.begin_chunk(kAttrs, kVersion, AGES_CHUNK_REQUIRED);
    out.put(n);
    for (uint32_t i = 0; i < columns && i < a.base.size(); ++i)
        if (defs[i].flags & wanted) out.put(Attr{defs[i].id, a.base[i], a.current[i]});
    out.end_chunk();

    write_tags(w, a, audience, out);

    out.begin_chunk(kCues, kVersion, AGES_CHUNK_REQUIRED);
    out.put(a.cues.size());
    for (const CueCount& c : a.cues) {
        out.put(c.tag);
        out.put(c.count);
    }
    out.end_chunk();
    if (!owner) return out.ok();

    out.begin_chunk(kGrants, kVersion, AGES_CHUNK_REQUIRED);
    out.put(a.grants.size());
    for (const Grant& g : a.grants) {
        GrantRecord r = {};
        r.net_id = net_grant_id(g);
        r.def = g.def->id;
        r.level = g.level;
        r.input_id = g.input_id;
        r.flags = g.flags & kGrantNetFlags;
        r.dynamic_tags = g.dynamic_tags;
        out.put(r);
    }
    out.end_chunk();

    uint32_t effects = 0;
    for (const ActiveEffect* e : a.effects)
        if (!(e->flags & (kEffectPredicted | kEffectRemoving))) ++effects;
    out.begin_chunk(kEffects, kVersion, AGES_CHUNK_REQUIRED);
    out.put(effects);
    for (const ActiveEffect* e : a.effects) {
        if (e->flags & (kEffectPredicted | kEffectRemoving)) continue;
        out.put(e->handle);
        if (!effects_net_write(w, *e, out)) return false;
    }
    out.end_chunk();

    const ActorNet* n_actor = w.net ? net_actor(*w.net, a.handle, false) : nullptr;
    out.begin_chunk(kAcks, kVersion, AGES_CHUNK_REQUIRED);
    for (int32_t i = 0; i < kKeyAckSlots; ++i) {
        Ack ack = {};
        if (n_actor) ack = Ack{n_actor->ring.slot[i].current, n_actor->ring.slot[i].base};
        out.put(ack);
    }
    out.end_chunk();
    return out.ok();
}

/* ---- read ----------------------------------------------------------------- */

// Everything but the effect records, parsed and checked before anything changes.
struct Snapshot {
    explicit Snapshot(Host h) : attrs(h, AGES_MEM_TEMP), tags(h, AGES_MEM_TEMP), cues(h, AGES_MEM_TEMP),
                                grants(h, AGES_MEM_TEMP)
    {
    }
    Header header = {};
    Array<Attr> attrs;
    Array<TagCount> tags, cues;
    Array<GrantRecord> grants;
    BlobReader effects;  // positioned at the first record
    uint32_t effect_count = 0;
    Ack acks[kKeyAckSlots] = {};
    uint32_t seen = 0;
};

template <class T>
ages_result read_list(BlobReader& r, Array<T>& out)
{
    uint32_t n = 0;
    const ages_result res = r.get(&n);
    return res < 0 ? res : r.read_array(&out, n);
}

ages_result parse(const void* data, uint64_t size, Snapshot& s)
{
    BlobReader r;
    ages_result res = r.open(data, size, kSystem);
    if (res < 0) return res;
    if (r.schema() != kVersion) return AGES_ERR_VERSION;
    ages_state_chunk c = {};
    while (r.next_chunk(&c)) {
        if (c.version != kVersion) return AGES_ERR_VERSION;
        uint32_t bit = 0;
        if (c.tag == kHeader) {
            bit = 1;
            res = r.get(&s.header);
        } else if (c.tag == kAttrs) {
            bit = 2;
            res = read_list(r, s.attrs);
        } else if (c.tag == kTags) {
            bit = 4;
            res = read_list(r, s.tags);
        } else if (c.tag == kCues) {
            bit = 8;
            res = read_list(r, s.cues);
        } else if (c.tag == kGrants) {
            bit = 16;
            res = read_list(r, s.grants);
        } else if (c.tag == kEffects) {
            bit = 32;
            res = r.get(&s.effect_count);
            s.effects = r;
        } else if (c.tag == kAcks) {
            bit = 64;
            res = r.read(s.acks, sizeof s.acks);
        } else {
            continue;
        }
        if (res < 0) return res;
        if (s.seen & bit) return AGES_ERR_CORRUPT_DATA;
        s.seen |= bit;
    }
    const uint32_t needed = s.header.audience == AGES_AB_AUDIENCE_OWNER ? 127u : 15u;
    if ((s.seen & needed) != needed || !__builtin_isfinite(s.header.level)) return AGES_ERR_CORRUPT_DATA;
    for (const Attr& x : s.attrs)
        if (!__builtin_isfinite(x.base) || !__builtin_isfinite(x.current)) return AGES_ERR_CORRUPT_DATA;
    const Array<TagCount>* lists[2] = {&s.tags, &s.cues};
    for (const Array<TagCount>* list : lists)
        for (const TagCount& x : *list)
            if (x.tag == AGES_TAG_NONE || x.count <= 0 || x.count > kMaxCount) return AGES_ERR_CORRUPT_DATA;
    for (const GrantRecord& g : s.grants)
        if (!g.net_id || !__builtin_isfinite(g.level) || g.dynamic_tags.count > AGES_TAG_SET_MAX)
            return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

void apply_effects(World& w, Journal& j, Actor& a, Snapshot& s)
{
    Array<uint64_t> listed(w.ctx->host, AGES_MEM_TEMP);
    bool complete = true;
    for (uint32_t i = 0; i < s.effect_count; ++i) {
        uint64_t server = 0;
        if (s.effects.get(&server) < 0) {
            complete = false;
            break;
        }
        uint32_t at = 0;
        while (at < j.effects.size() && !(j.effects[at].actor == a.handle && j.effects[at].server == server)) ++at;
        uint64_t existing = at < j.effects.size() ? j.effects[at].local : 0;
        if (existing && !effect_from(w, existing)) existing = 0;
        const uint64_t local = effects_net_read(w, a, existing, s.effects);
        if (!local) {
            complete = false;
            break;
        }
        if (at < j.effects.size()) j.effects[at].local = local;
        else j.effects.push(EffectMirror{a.handle, server, local});
        listed.push(server);
    }
    if (!complete) {
        // A record this world cannot read: keep what is there until the next one.
        logf(*w.ctx, AGES_LOG_WARN, "net: unreadable effect in a snapshot");
        return;
    }
    for (uint32_t i = j.effects.size(); i-- > 0;) {
        const EffectMirror m = j.effects[i];
        if (m.actor != a.handle) continue;
        bool still = false;
        for (uint64_t server : listed) still = still || server == m.server;
        if (still) continue;
        j.effects.remove_at(i);
        if (effect_from(w, m.local)) effects_remove(w, m.local, -1, false);
    }
}

void apply_grants(World& w, Actor& a, const Snapshot& s)
{
    for (const GrantRecord& r : s.grants) {
        if (Grant* g = net_find_grant(a, r.net_id)) {
            g->level = r.level;
            g->input_id = r.input_id;
            g->dynamic_tags = r.dynamic_tags;
            g->flags = (g->flags & ~AGES_AB_GRANT_PENDING_REMOVE) | (r.flags & AGES_AB_GRANT_PENDING_REMOVE);
            continue;
        }
        const Asset* def = w.ctx->find(r.def, AGES_AB_ASSET_ABILITY);
        if (!def) {
            logf(*w.ctx, AGES_LOG_WARN, "net: unknown ability %llu in a snapshot",
                 static_cast<unsigned long long>(r.def));
            continue;
        }
        Grant proto = {};
        proto.def = def;
        proto.net_id = r.net_id;
        proto.level = r.level;
        proto.input_id = r.input_id;
        proto.flags = r.flags & kGrantNetFlags;
        proto.dynamic_tags = r.dynamic_tags;
        const uint64_t handle = grant_insert(w, a, proto);
        if (!handle) continue;
        ages_ab_event e = make_event(a, AGES_AB_EV_ABILITY_GRANTED);
        e.handle = handle;
        e.asset = def->id;
        emit(w, a, e);
    }
    Array<uint64_t> gone(w.ctx->host, AGES_MEM_TEMP);
    for (const Grant& g : a.grants) {
        if (!g.net_id) continue;
        bool listed = false;
        for (const GrantRecord& r : s.grants) listed = listed || r.net_id == g.net_id;
        if (!listed) gone.push(g.handle);
    }
    for (uint64_t handle : gone) abilities_clear(w, handle, false);
}

// Move tag or cue counts by the change in what the server reports.
void apply_counts(World& w, Journal& j, Actor& a, const Array<TagCount>& now, uint32_t cue)
{
    Array<TagCount> delta(w.ctx->host, AGES_MEM_TEMP);
    for (uint32_t i = j.counts.size(); i-- > 0;) {
        const CountMirror m = j.counts[i];
        if (m.actor != a.handle || m.cue != cue) continue;
        delta.push(TagCount{m.tag, -m.count});
        j.counts.remove_at(i);
    }
    for (const TagCount& x : now) {
        j.counts.push(CountMirror{a.handle, x.tag, x.count, cue, 0});
        bool found = false;
        for (TagCount& d : delta)
            if (d.tag == x.tag) {
                d.count += x.count;
                found = true;
                break;
            }
        if (!found) delta.push(x);
    }
    CueParams p = {};
    p.instigator.id = a.handle;
    // Additions before removals, so a count never touches zero in passing.
    for (const TagCount& d : delta) {
        if (d.count <= 0) continue;
        if (!cue) {
            actor_tags_add(w, a, d.tag, d.count, true);
            continue;
        }
        for (int32_t i = 0; i < d.count; ++i)
            if (cue_add(w, a, d.tag)) {
                cue_emit(w, a, kCueOnActive, d.tag, p);
                cue_emit(w, a, kCueWhileActive, d.tag, p);
            }
    }
    for (const TagCount& d : delta) {
        if (d.count >= 0) continue;
        if (!cue) {
            actor_tags_add(w, a, d.tag, d.count, true);
            continue;
        }
        for (int32_t i = 0; i < -d.count; ++i)
            if (cue_remove(w, a, d.tag)) cue_emit(w, a, kCueRemoved, d.tag, p);
    }
}

void forget_dead_actors(World& w, Journal& j)
{
    for (uint32_t i = j.actors.size(); i-- > 0;)
        if (i < j.actors.size() && !actor_from(w, j.actors[i].actor)) net_forget_actor(j, j.actors[i].actor);
}

}  // namespace

ages_result AGES_CALL net_dirty_actors_api(ages_plugin_ctx* ctx, ages_ab_world world, uint64_t since_seq,
                                           ages_ab_actor* out, uint32_t capacity, uint32_t* out_count,
                                           uint64_t* out_seq)
{
    const World* w = ctx ? world_from(ctx, world) : nullptr;
    if (!w) return AGES_ERR_INVALID_HANDLE;
    if (!out_count || !out_seq || (capacity && !out)) return AGES_ERR_INVALID_ARG;
    uint64_t newest = net_stamp(*w);
    uint32_t n = 0;
    for (uint32_t d = 0; d < w->actor_ids.size(); ++d) {
        const Actor* a = actor_at(*w, d);
        if (!a || !a->net_id || a->net_seq <= since_seq) continue;
        if (n < capacity) out[n].id = a->handle;
        ++n;
        if (a->net_seq > newest) newest = a->net_seq;
    }
    *out_count = n;
    if (n > capacity) return AGES_ERR_BUFFER_TOO_SMALL;
    *out_seq = newest;
    return AGES_OK;
}

ages_result AGES_CALL net_write_actor_api(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                          int32_t audience, const ages_writer* out)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    const Actor* a = w ? actor_from(*w, actor.id) : nullptr;
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (!out || (audience != AGES_AB_AUDIENCE_OWNER && audience != AGES_AB_AUDIENCE_PROXY))
        return AGES_ERR_INVALID_ARG;
    if (w->desc.net_mode != AGES_AB_NET_SERVER) return AGES_ERR_STATE;
    BlobWriter blob(w->ctx->host, kSystem, kVersion);
    if (!write_snapshot(*w, *a, audience, blob)) return AGES_ERR_OUT_OF_MEMORY;
    return blob.finish(out);
}

ages_result AGES_CALL net_read_actor_api(ages_plugin_ctx* ctx, ages_ab_world world, ages_ab_actor actor,
                                         const void* data, uint64_t size)
{
    World* w = ctx ? world_from(ctx, world) : nullptr;
    Actor* a = w ? actor_from(*w, actor.id) : nullptr;
    if (!a) return AGES_ERR_INVALID_HANDLE;
    if (!data) return AGES_ERR_INVALID_ARG;
    if (w->in_range) return AGES_ERR_STATE;
    if (w->desc.net_mode != AGES_AB_NET_CLIENT) return AGES_ERR_STATE;
    Snapshot s(w->ctx->host);
    const ages_result res = parse(data, size, s);
    if (res < 0) return res;
    const bool owner = s.header.audience == AGES_AB_AUDIENCE_OWNER;
    if (s.header.net_id != a->net_id || owner != (a->role == AGES_AB_ROLE_AUTONOMOUS)) return AGES_ERR_INVALID_ARG;
    Journal* j = net_get(*w);
    if (!j) return AGES_ERR_OUT_OF_MEMORY;
    if (!net_actor(*j, a->handle, false)) forget_dead_actors(*w, *j);
    ActorNet* n = net_actor(*j, a->handle, true);
    if (!n) return AGES_ERR_OUT_OF_MEMORY;
    if (s.header.stamp < n->read_stamp) return AGES_OK;  // overtaken by a newer one
    n->read_stamp = s.header.stamp;

    ++a->flush_hold;
    a->level = s.header.level;
    if (owner) {
        apply_effects(*w, *j, *a, s);
        apply_grants(*w, *a, s);
    }
    apply_counts(*w, *j, *a, s.tags, 0);
    apply_counts(*w, *j, *a, s.cues, 1);
    for (const Attr& x : s.attrs) {
        const int32_t column = attr_index(*a, x.id);
        if (column < 0) continue;
        // A proxy has no modifiers of its own: it takes the server's result.
        a->base[uint32_t(column)] = owner ? x.base : x.current;
        attr_mark_dirty(*a, uint32_t(column));
    }
    if (owner) {
        // Acknowledged keys are the ring slots that changed since last time.
        int16_t acked[kKeyAckSlots];
        uint32_t count = 0;
        n = net_actor(*j, a->handle, false);
        for (int32_t i = 0; n && i < kKeyAckSlots; ++i) {
            ages_ab_pkey& slot = n->ring.slot[i];
            if (s.acks[i].current == slot.current && s.acks[i].base == slot.base) continue;
            slot = ages_ab_pkey{s.acks[i].current, s.acks[i].base, 0, 0};
            if (slot.current > 0) acked[count++] = slot.current;
        }
        for (uint32_t i = 0; i < count; ++i) net_ack_key(*w, acked[i]);
    }
    --a->flush_hold;
    net_settle_actor(*w, actor.id);
    net_flush_early(*w);
    return AGES_OK;
}

/* ---- ANET ----------------------------------------------------------------- */
// u16 key generator, u16 server key generator, u32 dirty counter, then the
// pending keys, journal, outbox, per-actor rings, mirrors and waiting messages
// (each u32 count + records), and u32 count x { actor, dirty stamp }.

namespace {

template <class T>
void put_list(BlobWriter& out, const Array<T>& list)
{
    out.put(list.size());
    out.write(list.data(), uint64_t(list.size()) * sizeof(T));
}

}  // namespace

bool net_state_save(const World& w, BlobWriter& out)
{
    if (!w.net) return out.ok();
    const Journal& j = *w.net;
    out.begin_chunk(kNetState, kVersion, AGES_CHUNK_REQUIRED);
    out.put(j.gen.next);
    out.put(j.server_gen.next);
    out.put(j.counter);
    put_list(out, j.pending);
    put_list(out, j.records);
    put_list(out, j.outbox);
    put_list(out, j.actors);
    put_list(out, j.effects);
    put_list(out, j.counts);
    put_list(out, j.early);
    uint32_t actors = 0;
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d)
        if (actor_at(w, d)) ++actors;
    out.put(actors);
    for (uint32_t d = 0; d < w.actor_ids.size(); ++d)
        if (const Actor* a = actor_at(w, d)) {
            out.put(a->handle);
            out.put(a->net_seq);
        }
    out.end_chunk();
    return out.ok();
}

ages_result net_state_load(World& w, BlobReader& r, const ages_state_chunk& chunk)
{
    if (chunk.tag != kNetState) return AGES_ERR_NOT_FOUND;
    if (chunk.version != kVersion) return AGES_ERR_VERSION;
    Journal* j = net_get(w);
    if (!j) return AGES_ERR_OUT_OF_MEMORY;
    ages_result res = r.get(&j->gen.next);
    if (res >= 0) res = r.get(&j->server_gen.next);
    if (res >= 0) res = r.get(&j->counter);
    if (res >= 0) res = read_list(r, j->pending);
    if (res >= 0) res = read_list(r, j->records);
    if (res >= 0) res = read_list(r, j->outbox);
    if (res >= 0) res = read_list(r, j->actors);
    if (res >= 0) res = read_list(r, j->effects);
    if (res >= 0) res = read_list(r, j->counts);
    if (res >= 0) res = read_list(r, j->early);
    uint32_t actors = 0;
    if (res >= 0) res = r.get(&actors);
    for (uint32_t i = 0; res >= 0 && i < actors; ++i) {
        uint64_t handle = 0, stamp = 0;
        res = r.get(&handle);
        if (res >= 0) res = r.get(&stamp);
        if (res < 0) break;
        Actor* a = actor_from(w, handle);
        if (!a) return AGES_ERR_CORRUPT_DATA;
        a->net_seq = stamp;
    }
    if (res >= 0 && (j->gen.next <= 0 || j->server_gen.next <= 0 || r.remaining() >= 8)) res = AGES_ERR_CORRUPT_DATA;
    return res;
}

}  // namespace ab
}  // namespace ages
