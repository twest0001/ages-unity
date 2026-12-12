// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs (DESIGN section 6): the same bytes are the hot-swap payload and the
// save game. Aggregators and effect tag counts are rebuilt, not saved.
#include <string.h>

#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "iface_net.hpp"
#include "runtime.hpp"
#include "ages/core/blob.hpp"

#ifdef AGES_AB_TEST_STATE_SCHEMA  // test-only image, see plugin.cpp
#define AB_STATE_SCHEMA AGES_AB_TEST_STATE_SCHEMA
#else
#define AB_STATE_SCHEMA AGES_ABILITY_STATE_SCHEMA
#endif

namespace ages {
namespace ab {

namespace {

constexpr uint32_t kAref = AGES_FOURCC('A', 'R', 'E', 'F');
constexpr uint32_t kAwld = AGES_FOURCC('A', 'W', 'L', 'D');
constexpr uint32_t kAact = AGES_FOURCC('A', 'A', 'C', 'T');
constexpr uint32_t kAatr = AGES_FOURCC('A', 'A', 'T', 'R');
constexpr uint32_t kAtag = AGES_FOURCC('A', 'T', 'A', 'G');
constexpr uint32_t kAeff = AGES_FOURCC('A', 'E', 'F', 'F');
constexpr uint32_t kAwch = AGES_FOURCC('A', 'W', 'C', 'H');
constexpr uint32_t kAevq = AGES_FOURCC('A', 'E', 'V', 'Q');
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxWorlds = 1024;

struct AssetRef {
    uint64_t id;
    int32_t kind;
    uint32_t version;
    uint32_t crc;
    uint32_t zero;
};
struct WorldRecord {
    uint64_t handle;
    ages_ab_world_desc desc;
    double time;
    uint64_t frame_seq;
    uint32_t rng[4];
    uint32_t event_seq;
    uint32_t zero;
};
static_assert(sizeof(AssetRef) == 24 && sizeof(WorldRecord) == 80, "no padding");
struct ActorRecord {
    uint64_t handle, schema, user, net_id, owner_peer, order_seq;
    float level;
    int32_t role;
    uint32_t flags;
    uint32_t zero;
};
static_assert(sizeof(ActorRecord) == 64, "no padding");

bool add_ref(Array<AssetRef>& refs, const Asset* a)
{
    uint32_t lo = 0, hi = refs.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (refs[mid].id < a->id) lo = mid + 1;
        else hi = mid;
    }
    if (lo < refs.size() && refs[lo].id == a->id) return true;
    const ages_ab_asset_header& h = *reinterpret_cast<const ages_ab_asset_header*>(a->blob);
    return refs.insert(lo, AssetRef{a->id, a->kind, h.version, a->crc, 0});
}

void save_world(World& w, BlobWriter& out)
{
    out.begin_chunk(kAact, kVersion, AGES_CHUNK_REQUIRED);
    out.put(w.handle);
    w.actor_ids.save(out);
    for (const Actor* a : w.actors) {
        if (!a) continue;
        out.put(ActorRecord{a->handle, a->schema->id, a->user, a->net_id, a->owner_peer, a->order_seq, a->level, a->role,
                            a->flags, 0});
    }
    out.end_chunk();

    out.begin_chunk(kAatr, kVersion, AGES_CHUNK_REQUIRED);
    for (const Actor* a : w.actors) {
        if (!a) continue;
        const SchemaLink& s = schema_of(*a);
        out.put(s.count);
        for (uint32_t c = 0; c < s.count; ++c) out.put(s.attributes[c].id);
        out.write(a->base.data(), uint64_t(s.count) * 4u);
        out.write(a->current.data(), uint64_t(s.count) * 4u);
    }
    out.end_chunk();

    out.begin_chunk(kAtag, kVersion, AGES_CHUNK_REQUIRED);
    for (const Actor* a : w.actors) {
        if (!a) continue;
        out.put(a->loose.size());
        out.write(a->loose.data(), uint64_t(a->loose.size()) * sizeof(TagCount));
        out.put(a->blocked_loose.size());
        out.write(a->blocked_loose.data(), uint64_t(a->blocked_loose.size()) * sizeof(TagCount));
        out.put(a->activation_inhibit);
        out.put(a->cues.size());
        out.write(a->cues.data(), uint64_t(a->cues.size()) * sizeof(CueCount));
    }
    out.end_chunk();

    out.begin_chunk(kAeff, kVersion, AGES_CHUNK_REQUIRED);
    effects_save(w, out);
    out.end_chunk();

    out.begin_chunk(kAwch, kVersion, AGES_CHUNK_REQUIRED);
    for (const Actor* a : w.actors) {
        if (!a) continue;
        out.put(a->watches.size());
        out.write(a->watches.data(), uint64_t(a->watches.size()) * sizeof(Watch));
    }
    out.end_chunk();

    out.begin_chunk(kAevq, kVersion, 0);  // a reader may drop unconsumed events
    out.put(w.events.size());
    out.write(w.events.data(), uint64_t(w.events.size()) * sizeof(ages_ab_event));
    out.end_chunk();

    abl_state_save(w, out);
    net_state_save(w, out);
}

}  // namespace

ages_result state_save_all(Context& ctx, const ages_writer* out)
{
    if (!out || !out->write) return AGES_ERR_INVALID_ARG;
    uint32_t world_count = 0;
    for (World* w : ctx.worlds) {
        if (!w) continue;
        if (w->in_frame) return AGES_ERR_STATE;
        effects_collect(*w);
        ++world_count;
    }

    Array<AssetRef> refs(ctx.host, AGES_MEM_TEMP);
    // Thousands of records share a few assets: skip the ones just recorded.
    const Asset* recent[64] = {};
    const auto note = [&](const Asset* asset) {
        const Asset*& slot = recent[(uint64_t(reinterpret_cast<uintptr_t>(asset)) * 0x9E3779B97F4A7C15ull) >> 58];
        if (slot == asset) return true;
        slot = asset;
        return add_ref(refs, asset);
    };
    for (const World* w : ctx.worlds) {
        if (!w) continue;
        for (uint32_t i = 0; i < w->actors.size(); ++i) {
            prefetch_effects(*w, i);
            const Actor* a = w->actors[i];
            if (!a) continue;
            bool ok = note(a->schema);
            for (const ActiveEffect* e : a->effects) ok &= note(e->def);
            for (const Grant& g : a->grants) ok &= note(g.def);
            if (!ok) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    BlobWriter blob(ctx.host, "ability", AB_STATE_SCHEMA);
    blob.reserve(ctx.saved_size + ctx.saved_size / 8);  // as large as last time
    blob.begin_chunk(kAref, kVersion, AGES_CHUNK_REQUIRED);
    blob.put(refs.size());
    blob.write(refs.data(), uint64_t(refs.size()) * sizeof(AssetRef));
    blob.end_chunk();

    blob.begin_chunk(kAwld, kVersion, AGES_CHUNK_REQUIRED);
    ctx.world_ids.save(blob);
    blob.put(world_count);
    for (const World* w : ctx.worlds) {
        if (!w) continue;
        WorldRecord r = {};
        r.handle = w->handle;
        r.desc = w->desc;
        r.time = w->time;
        r.frame_seq = w->frame_seq;
        memcpy(r.rng, w->rng.s, sizeof r.rng);
        r.event_seq = w->event_seq;
        blob.put(r);
    }
    blob.end_chunk();

    for (World* w : ctx.worlds)
        if (w) save_world(*w, blob);
    ctx.saved_size = blob.size();
    return blob.finish(out);
}

namespace {

constexpr ages_result kBad = AGES_ERR_CORRUPT_DATA;

template <class T>
ages_result read_list(BlobReader& r, Array<T>& out, uint32_t max)
{
    uint32_t n = 0;
    if (r.get(&n) < 0 || n > max) return kBad;
    return r.read_array(&out, n);
}

ages_result load_actors(World& w, BlobReader& r)
{
    const ages_result res = w.actor_ids.load(r);
    if (res < 0) return res;
    for (uint32_t i = 0; i < w.actor_ids.size(); ++i) {
        ActorRecord rec;
        if (r.get(&rec) < 0 || rec.handle != w.actor_ids.id_at(i) || rec.level - rec.level != 0.0f) return kBad;
        const Asset* schema = w.ctx->find(rec.schema, AGES_AB_ASSET_SCHEMA);
        if (!schema || rec.role < AGES_AB_ROLE_AUTHORITY || rec.role > AGES_AB_ROLE_SIMULATED) return kBad;
        Actor* a = actor_new(w, rec.handle, *schema);
        if (!a) return AGES_ERR_OUT_OF_MEMORY;
        a->user = rec.user;
        a->net_id = rec.net_id;
        a->owner_peer = rec.owner_peer;
        a->order_seq = rec.order_seq;
        a->level = rec.level;
        a->role = rec.role;
        a->flags = rec.flags;
        if (!actor_init_attributes(w, *a)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return AGES_OK;
}

ages_result load_attributes(World& w, BlobReader& r)
{
    for (Actor* a : w.actors) {
        if (!a) continue;
        uint32_t n = 0;
        uint32_t ids[256];
        float base[256], current[256];
        if (r.get(&n) < 0 || n > 256 || r.read(ids, uint64_t(n) * 4u) < 0 || r.read(base, uint64_t(n) * 4u) < 0
            || r.read(current, uint64_t(n) * 4u) < 0)
            return kBad;
        for (uint32_t i = 0; i < n; ++i) {  // by id: the schema may have changed
            const int32_t c = attr_index(*a, ids[i]);
            if (c < 0) continue;
            a->base[uint32_t(c)] = base[i];
            a->current[uint32_t(c)] = current[i];
        }
    }
    return AGES_OK;
}

bool sorted_counts(const Array<TagCount>& list)
{
    for (uint32_t i = 0; i < list.size(); ++i)
        if (list[i].count <= 0 || !list[i].tag || (i && list[i].tag <= list[i - 1].tag)) return false;
    return true;
}

// Reference counts are incremented later, so a saved one near the int32 limit
// would overflow.
constexpr int32_t kMaxCount = 1 << 30;

template <class T>
bool counts_ok(const Array<T>& list)
{
    for (uint32_t i = 0; i < list.size(); ++i)
        if (list[i].count <= 0 || list[i].count > kMaxCount) return false;
    return true;
}

ages_result load_tags(World& w, BlobReader& r)
{
    for (Actor* a : w.actors) {
        if (!a) continue;
        ages_result res = read_list(r, a->loose, 1u << 16);
        if (res >= 0) res = read_list(r, a->blocked_loose, 1u << 16);
        if (res >= 0 && r.get(&a->activation_inhibit) < 0) res = kBad;
        if (res >= 0) res = read_list(r, a->cues, 1u << 16);
        if (res < 0) return res;
        if (!sorted_counts(a->loose) || !sorted_counts(a->blocked_loose) || !counts_ok(a->cues)
            || a->activation_inhibit > kMaxCount || a->activation_inhibit < -kMaxCount)
            return kBad;
    }
    return AGES_OK;
}

ages_result load_watches(World& w, BlobReader& r)
{
    for (Actor* a : w.actors) {
        if (!a) continue;
        const ages_result res = read_list(r, a->watches, 1u << 16);
        if (res < 0) return res;
        if (!counts_ok(a->watches)) return kBad;
    }
    return AGES_OK;
}

struct Loaded {
    explicit Loaded(Host h) : worlds(h) {}
    Array<World*> worlds;   // by slot; owned until committed
    Array<uint64_t> order;  // handles in saved order
};

void discard(Context& ctx, Array<World*>& worlds)
{
    for (World* w : worlds) {
        if (!w) continue;
        world_destroy_all(*w);
        ctx.host.destroy(w);
    }
    worlds.clear();
}

ages_result load_into(Context& ctx, BlobReader& r, Array<World*>& worlds, HandlePool& ids, Array<uint64_t>& changed)
{
    ages_state_chunk chunk;
    if (!r.next_chunk(&chunk) || chunk.tag != kAref) return kBad;
    if (chunk.version != kVersion) return AGES_ERR_VERSION;
    uint32_t n = 0;
    if (r.get(&n) < 0) return kBad;
    for (uint32_t i = 0; i < n; ++i) {
        AssetRef ref;
        if (r.get(&ref) < 0) return kBad;
        const Asset* a = ctx.find(ref.id, ref.kind);
        if (!a) {
            logf(ctx, AGES_LOG_ERROR, "state_load: asset %llu is not registered", static_cast<unsigned long long>(ref.id));
            return AGES_ERR_INVALID_ARG;
        }
        if (a->crc != ref.crc) {
            logf(ctx, AGES_LOG_WARN, "state_load: asset %llu changed since the save", static_cast<unsigned long long>(ref.id));
            if (!changed.push(ref.id)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    if (!r.next_chunk(&chunk) || chunk.tag != kAwld) return kBad;
    if (chunk.version != kVersion) return AGES_ERR_VERSION;
    ages_result res = ids.load(r);
    if (res < 0) return res;
    uint32_t count = 0;
    if (r.get(&count) < 0 || count > kMaxWorlds || count != ids.size()) return kBad;
    if (!worlds.resize(ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    Array<uint32_t> order(ctx.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < count; ++i) {
        WorldRecord rec;
        if (r.get(&rec) < 0 || rec.handle != ids.id_at(i) || rec.time - rec.time != 0.0) return kBad;
        World* w = world_new(ctx, rec.handle, rec.desc);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        worlds[HandlePool::index(rec.handle)] = w;
        w->time = rec.time;
        w->frame_seq = rec.frame_seq;
        memcpy(w->rng.s, rec.rng, sizeof rec.rng);
        w->event_seq = rec.event_seq;
        if (!order.push(HandlePool::index(rec.handle))) return AGES_ERR_OUT_OF_MEMORY;
    }

    World* w = nullptr;
    uint32_t next_world = 0, seen = 0;  // sections seen for the current world
    while (r.next_chunk(&chunk)) {
        const uint32_t sections[] = {kAact, kAatr, kAtag, kAeff, kAwch};
        int32_t section = -1;
        for (int32_t i = 0; i < 5; ++i)
            if (chunk.tag == sections[i]) section = i;
        if (section >= 0) {
            if (chunk.version != kVersion) return AGES_ERR_VERSION;
            if (section == 0) {
                if ((w && seen != 5) || next_world >= order.size()) return kBad;
                w = worlds[order[next_world++]];
                seen = 0;
                uint64_t handle = 0;
                if (r.get(&handle) < 0 || handle != w->handle) return kBad;
            }
            if (!w || uint32_t(section) != seen) return kBad;
            ++seen;
            res = section == 0 ? load_actors(*w, r)
                : section == 1 ? load_attributes(*w, r)
                : section == 2 ? load_tags(*w, r)
                : section == 3 ? effects_load(*w, r)
                               : load_watches(*w, r);
        } else if (!w || seen != 5) {
            return kBad;
        } else if (chunk.tag == kAevq) {
            res = chunk.version == kVersion ? read_list(r, w->events, 1u << 24) : AGES_ERR_VERSION;
        } else {
            res = abl_state_load(*w, r, chunk);
            if (res == AGES_ERR_NOT_FOUND) res = net_state_load(*w, r, chunk);
            if (res == AGES_ERR_NOT_FOUND) res = (chunk.flags & AGES_CHUNK_REQUIRED) ? kBad : AGES_OK;
        }
        if (res < 0) return res;
    }
    if (next_world != order.size() || (w && seen != 5)) return kBad;
    return AGES_OK;
}

}  // namespace

ages_result state_load_all(Context& ctx, const void* data, uint64_t size)
{
    if (!data) return AGES_ERR_INVALID_ARG;
    if (!ctx.linked) return AGES_ERR_STATE;  // assets come first (ARCHITECTURE 3, step 4)
    for (const World* w : ctx.worlds)
        if (w && w->in_frame) return AGES_ERR_STATE;
    BlobReader r;
    const ages_result opened = r.open(data, size, "ability");
    if (opened < 0) return opened;
    if (r.schema() != AB_STATE_SCHEMA) return AGES_ERR_VERSION;

    Array<World*> worlds(ctx.host);
    Array<uint64_t> changed(ctx.host, AGES_MEM_TEMP);
    HandlePool ids(ctx.host);
    const ages_result res = load_into(ctx, r, worlds, ids, changed);
    if (res < 0) {
        discard(ctx, worlds);
        return res;
    }

    // Commit: replace the live worlds, then rebuild what is not saved.
    discard(ctx, ctx.worlds);
    r.rewind();
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk))
        if (chunk.tag == kAwld) break;
    if (ctx.world_ids.load(r) < 0) {
        discard(ctx, worlds);
        return kBad;
    }
    ctx.worlds.swap(worlds);
    for (World* w : ctx.worlds) {
        if (!w) continue;
        if (changed.empty()) {
            effects_rebuild(*w);
            for (Actor* a : w->actors)
                if (a) {  // the saved values are current
                    for (uint8_t& d : a->dirty) d = 0;
                    a->dirty_count = 0;
                }
        } else {
            for (const uint64_t id : changed) effects_mark_changed(*w, id);
            effects_relink(*w);
        }
    }
    return AGES_OK;
}

}  // namespace ab
}  // namespace ages
