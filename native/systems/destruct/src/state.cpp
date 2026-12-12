// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: chunk DSHD (world handle pool), then one DSWD per world in id
// order. Assets are not saved: the host registers them again before state_load.
// Builders are not saved. The blob is untrusted.
#include <string.h>

#include "ages/core/blob.hpp"
#include "context.hpp"

namespace ages::destruct {

namespace {

constexpr uint32_t kHeadTag = AGES_FOURCC('D', 'S', 'H', 'D');
constexpr uint32_t kWorldTag = AGES_FOURCC('D', 'S', 'W', 'D');
constexpr uint32_t kChunkVersion = 1;  // DSHD
constexpr uint32_t kWorldVersion = 3;  // DSWD: 2 adds the extras below, 3 each object's wear; 1 and 2 still load

struct WorldExtra {
    ages_destruct_budget_desc budget;
    uint64_t next_born;
    uint32_t culled_total, _pad0;
};

struct ObjectExtra {
    ages_vec3 scale;
    float _pad0;
};

struct BodyExtra {
    uint64_t born;
    float asleep_time, cull_time, cull_duration;
    uint32_t frozen;
};

struct ObjectRecord {
    uint64_t asset_id, user, content_hash;
    ages_transform transform;
    uint32_t flags, state_flags, released_count, node_count;
    float damage_scale;
    uint32_t _pad0;
};

struct BodyRecord {
    uint64_t object;                  // 0 = destroyed, waiting for its op to be drained
    ages_transform transform;
    ages_vec3 linear_velocity, angular_velocity;
    uint32_t cluster_node, state_flags, dirty, member_count;
    int32_t type;
    float scale;
    epic::RemovalState removal;
    uint32_t _pad0;
};

bool finite(float v) { return __builtin_isfinite(v); }
bool finite3(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); } // AGES-AXIS-OK: validation
bool finite_transform(const ages_transform& t)
{
    const ages_quat q = t.rot;
    return finite3(t.pos) && finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w); // AGES-AXIS-OK: validation
}

template <class T>
bool put_list(BlobWriter& w, const Array<T>& a)
{
    const uint32_t n = a.size();
    return w.put(n) && (!n || w.write(a.data(), uint64_t(n) * sizeof(T)));
}

template <class T>
ages_result get_list(BlobReader& r, Array<T>* out)
{
    uint32_t n = 0;
    const ages_result res = r.get(&n);
    return res < 0 ? res : r.read_array(out, n);
}

bool save_world(BlobWriter& out, uint64_t id, const World& w)
{
    if (!out.begin_chunk(kWorldTag, kWorldVersion, AGES_CHUNK_REQUIRED)) return false;
    WorldExtra extra{};
    extra.budget = w.budget;
    extra.next_born = w.next_born;
    extra.culled_total = w.culled_total;
    if (!out.put(id) || !out.put(w.desc) || !out.put(extra) || !w.object_ids.save(out) || !w.body_ids.save(out)) return false;
    for (uint32_t i = 0; i < w.object_ids.size(); ++i) {
        const Object& o = *w.objects[w.object_ids.index_at(i)];
        ObjectRecord r{};
        r.asset_id = o.asset_id;
        r.user = o.user;
        r.content_hash = o.asset->content_hash;
        r.transform = o.transform;
        r.flags = o.flags;
        r.state_flags = o.state_flags;
        r.released_count = o.released_count;
        r.node_count = o.asset->view.node_count;
        r.damage_scale = o.damage_scale;
        const ObjectExtra x{o.scale, 0.0f};
        if (!out.put(r) || !out.put(x) || !out.write(o.node_flags.data(), r.node_count) ||
            !out.write(o.damage.data(), uint64_t(r.node_count) * sizeof(float)) ||
            !out.write(o.strain.data(), uint64_t(r.node_count) * sizeof(float)) ||
            !out.write(o.impulse.data(), uint64_t(r.node_count) * sizeof(float)) ||
            !out.write(o.owner.data(), uint64_t(r.node_count) * sizeof(uint32_t)) ||
            !out.write(o.wear.data(), uint64_t(r.node_count) * sizeof(float)))
            return false;
    }
    for (uint32_t i = 0; i < w.body_ids.size(); ++i) {
        const Body& b = *w.bodies[w.body_ids.index_at(i)];
        BodyRecord r{};
        r.object = b.object;
        r.transform = b.transform;
        r.linear_velocity = b.linear_velocity;
        r.angular_velocity = b.angular_velocity;
        r.cluster_node = b.cluster_node;
        r.state_flags = b.state_flags;
        r.dirty = (b.dirty ? 1u : 0u) | (b.severed ? 2u : 0u);
        r.member_count = b.members.size();
        r.type = b.type;
        r.scale = b.scale;
        r.removal = b.removal;
        const BodyExtra x{b.born, b.asleep_time, b.cull_time, b.cull_duration, b.frozen ? 1u : 0u};
        if (!out.put(r) || !out.put(x) ||
            (r.member_count && !out.write(b.members.data(), uint64_t(r.member_count) * sizeof(uint32_t))))
            return false;
    }
    return put_list(out, w.ops) && put_list(out, w.events) && put_list(out, w.momentum) && out.end_chunk();
}

// Objects and bodies are stored in their slot arrays as soon as they exist, so a
// failure anywhere is cleaned up by destroying the world.
ages_result load_world(ages_plugin_ctx& ctx, BlobReader& in, World& w, uint32_t version)
{
    if (version >= 2) {
        WorldExtra extra{};
        if (in.get(&extra) < 0) return AGES_ERR_CORRUPT_DATA;
        const ages_destruct_budget_desc& g = extra.budget;
        if (g.size && (g.size != sizeof(g) || g.version != AGES_DESTRUCT_BUDGET_DESC_VERSION || !(g.freeze_after_sleep >= 0.0f) ||
                       !(g.min_volume >= 0.0f) || !(g.removal_duration >= 0.0f) || !finite(g.freeze_after_sleep) ||
                       !finite(g.min_volume) || !finite(g.removal_duration)))
            return AGES_ERR_CORRUPT_DATA;
        w.budget = g.size ? g : ages_destruct_budget_desc{};
        w.next_born = extra.next_born;
        w.culled_total = extra.culled_total;
    }
    ages_result res = w.object_ids.load(in);
    if (res >= 0) res = w.body_ids.load(in);
    if (res < 0) return res;
    if (!w.objects.resize(w.object_ids.slot_count()) || !w.bodies.resize(w.body_ids.slot_count()))
        return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t i = 0; i < w.object_ids.size(); ++i) {
        const uint64_t id = w.object_ids.id_at(i);
        ObjectRecord r{};
        if (in.get(&r) < 0) return AGES_ERR_CORRUPT_DATA;
        ObjectExtra x{{1.0f, 1.0f, 1.0f}, 0.0f};
        if (version >= 2 && in.get(&x) < 0) return AGES_ERR_CORRUPT_DATA;
        if (!finite3(x.scale) || !(x.scale.x > 0.0f) || !(x.scale.y > 0.0f) || !(x.scale.z > 0.0f)) // AGES-AXIS-OK: per-axis scale
            return AGES_ERR_CORRUPT_DATA;
        AssetData* asset = find_asset(ctx, r.asset_id);
        if (!asset) return AGES_ERR_NOT_FOUND;
        if (asset->content_hash != r.content_hash) return AGES_ERR_STATE;
        if (r.node_count != asset->view.node_count || !finite_transform(r.transform) || !finite(r.damage_scale) ||
            !(r.damage_scale > 0.0f))
            return AGES_ERR_CORRUPT_DATA;
        Object* o = w.host.create<Object>(w.host);
        if (!o) return AGES_ERR_OUT_OF_MEMORY;
        o->id = id;
        o->asset_id = r.asset_id;
        o->asset = asset;
        ++asset->users;
        w.objects[HandlePool::index(id)] = o;
        o->user = r.user;
        o->flags = r.flags;
        o->state_flags = r.state_flags;
        o->released_count = r.released_count;
        o->damage_scale = r.damage_scale;
        o->transform = r.transform;
        o->scale = x.scale;
        o->volume_scale = x.scale.x * x.scale.y * x.scale.z; // AGES-AXIS-OK: per-axis scale
        res = in.read_array(&o->node_flags, r.node_count);
        if (res >= 0) res = in.read_array(&o->damage, r.node_count);
        if (res >= 0) res = in.read_array(&o->strain, r.node_count);
        if (res >= 0) res = in.read_array(&o->impulse, r.node_count);
        if (res >= 0) res = in.read_array(&o->owner, r.node_count);
        if (res >= 0) {
            if (version >= 3) res = in.read_array(&o->wear, r.node_count);
            else if (!o->wear.resize(r.node_count)) return AGES_ERR_OUT_OF_MEMORY;
        }
        if (res < 0) return res;
        for (uint32_t n = 0; n < r.node_count; ++n)
            if (!finite(o->damage[n]) || !finite(o->strain[n]) || !finite(o->impulse[n]) || !finite(o->wear[n]) ||
                o->wear[n] < 0.0f)
                return AGES_ERR_CORRUPT_DATA;
    }

    for (uint32_t i = 0; i < w.body_ids.size(); ++i) {
        const uint64_t id = w.body_ids.id_at(i);
        BodyRecord r{};
        if (in.get(&r) < 0) return AGES_ERR_CORRUPT_DATA;
        BodyExtra x{i, 0.0f, -1.0f, 0.0f, 0};
        if (version >= 2 && in.get(&x) < 0) return AGES_ERR_CORRUPT_DATA;
        if (!finite(x.asleep_time) || !finite(x.cull_time) || !(x.cull_duration >= 0.0f) || !finite(x.cull_duration) || x.frozen > 1)
            return AGES_ERR_CORRUPT_DATA;
        Object* o = r.object ? w.object(r.object) : nullptr;
        if (r.object && !o) return AGES_ERR_CORRUPT_DATA;
        const uint32_t nodes = o ? o->asset->view.node_count : 0;
        if (r.member_count > nodes || (o && (r.cluster_node >= nodes || !r.member_count))) return AGES_ERR_CORRUPT_DATA;
        if (r.type < AGES_DESTRUCT_BODY_STATIC || r.type > AGES_DESTRUCT_BODY_DYNAMIC || !finite_transform(r.transform) ||
            !finite3(r.linear_velocity) || !finite3(r.angular_velocity) || !(r.scale >= 0.0f && r.scale <= 1.0f))
            return AGES_ERR_CORRUPT_DATA;
        Body* b = w.host.create<Body>(w.host);
        if (!b) return AGES_ERR_OUT_OF_MEMORY;
        b->id = id;
        w.bodies[HandlePool::index(id)] = b;
        b->object = r.object;
        b->cluster_node = r.cluster_node;
        b->type = r.type;
        b->state_flags = r.state_flags;
        b->transform = r.transform;
        b->linear_velocity = r.linear_velocity;
        b->angular_velocity = r.angular_velocity;
        b->removal = r.removal;
        b->scale = r.scale;
        b->dirty = (r.dirty & 1u) != 0;
        b->severed = (r.dirty & 2u) != 0;
        b->born = x.born;
        b->asleep_time = x.asleep_time;
        b->cull_time = x.cull_time;
        b->cull_duration = x.cull_duration;
        b->frozen = x.frozen != 0;
        res = in.read_array(&b->members, r.member_count);
        if (res < 0) return res;
        for (uint32_t m : b->members)
            if (m >= nodes) return AGES_ERR_CORRUPT_DATA;
        if (o) {
            ++o->body_count;
            if (!refresh_shapes(w, *o, *b)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    if (version < 2) w.next_born = w.body_ids.size();

    // Every owned node names a live body of the same object.
    for (const Object* o : w.objects) {
        if (!o) continue;
        for (uint32_t slot : o->owner) {
            if (!slot) continue;
            if (slot > w.bodies.size() || !w.bodies[slot - 1] || w.bodies[slot - 1]->object != o->id)
                return AGES_ERR_CORRUPT_DATA;
        }
    }

    res = get_list(in, &w.ops);
    if (res >= 0) res = get_list(in, &w.events);
    if (res >= 0) res = get_list(in, &w.momentum);
    if (res < 0) return res;
    for (const ages_destruct_op& op : w.ops) {
        if (op.kind < AGES_DESTRUCT_OP_BODY_CREATE || op.kind > AGES_DESTRUCT_OP_OTHER_SET_VELOCITY)
            return AGES_ERR_CORRUPT_DATA;
        const Body* b = w.body(op.body.id);
        if (op.kind == AGES_DESTRUCT_OP_BODY_DESTROY && b && b->object) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

ages_result load_chunks(ages_plugin_ctx& ctx, BlobReader& in)
{
    ages_state_chunk chunk{};
    if (!in.next_chunk(&chunk) || chunk.tag != kHeadTag || chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
    ages_result res = ctx.world_ids.load(in);
    if (res < 0) return res;
    uint32_t loaded = 0;
    while (in.next_chunk(&chunk)) {
        if (chunk.tag != kWorldTag) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_VERSION;
            continue;
        }
        if (chunk.version < 1 || chunk.version > kWorldVersion) return AGES_ERR_VERSION;
        uint64_t id = 0;
        ages_destruct_world_desc desc{};
        if (in.get(&id) < 0 || in.get(&desc) < 0) return AGES_ERR_CORRUPT_DATA;
        if (!ctx.world_ids.valid(id) || ctx.worlds[HandlePool::index(id)] || desc.size != sizeof(desc) ||
            desc.version != AGES_DESTRUCT_WORLD_DESC_VERSION ||
            !(desc.breaking_momentum_keep >= 0.0f && desc.breaking_momentum_keep <= 1.0f))
            return AGES_ERR_CORRUPT_DATA;
        const Host host(ctx.host);
        World* w = host.create<World>(host, desc);
        if (!w) return AGES_ERR_OUT_OF_MEMORY;
        ctx.worlds[HandlePool::index(id)] = w;
        res = load_world(ctx, in, *w, chunk.version);
        if (res < 0) return res;
        ++loaded;
    }
    return loaded == ctx.world_ids.size() ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

} // namespace

ages_result save_state(const ages_plugin_ctx& ctx, const ages_writer* out)
{
    BlobWriter blob(Host(ctx.host), "destruct", AGES_DESTRUCT_STATE_SCHEMA);
    bool ok = blob.begin_chunk(kHeadTag, kChunkVersion, AGES_CHUNK_REQUIRED) && ctx.world_ids.save(blob) && blob.end_chunk();
    for (uint32_t i = 0; ok && i < ctx.world_ids.size(); ++i)
        ok = save_world(blob, ctx.world_ids.id_at(i), *ctx.worlds[ctx.world_ids.index_at(i)]);
    const ages_result res = blob.finish(out);
    return res < 0 || ok ? res : AGES_ERR_OUT_OF_MEMORY;
}

ages_result load_state(ages_plugin_ctx& ctx, const void* data, uint64_t size)
{
    if (ctx.world_ids.size()) return AGES_ERR_STATE;
    BlobReader in;
    ages_result res = in.open(data, size, "destruct");
    if (res < 0) return res;
    if (in.schema() < 1 || in.schema() > AGES_DESTRUCT_STATE_SCHEMA) return AGES_ERR_VERSION;
    res = load_chunks(ctx, in);
    if (res < 0) { // leave the context empty
        for (World*& w : ctx.worlds) {
            Host(ctx.host).destroy(w);
            w = nullptr;
        }
        ctx.world_ids.clear();
    }
    return res;
}

} // namespace ages::destruct
