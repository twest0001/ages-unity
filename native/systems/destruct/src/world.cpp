// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The model is described in ages_destruct.h; the breaking rules themselves are in
// epic/. Everything iterates handles in id order, so results are deterministic.
// After AGES_ERR_OUT_OF_MEMORY a world may be partly updated.
#include "world.hpp"

#include <string.h>

#include "ages/core/dmath.hpp"
#include "builder_internal.hpp"

namespace ages::destruct {

namespace {

constexpr uint32_t kMaxShapes = 256;

bool finite(float v) { return __builtin_isfinite(v); }
bool finite3(const ages_vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); } // AGES-AXIS-OK: validation
bool finite_transform(const ages_transform& t)
{
    const ages_quat q = t.rot;
    return finite3(t.pos) && finite(q.x) && finite(q.y) && finite(q.z) && finite(q.w); // AGES-AXIS-OK: validation
}

uint32_t max_shapes(const World& w)
{
    const uint32_t m = w.desc.max_shapes_per_body;
    return m ? m : kMaxShapes;
}

ages_vec3 to_world(const ages_transform& t, ages_vec3 local) { return dmath::add(t.pos, dmath::quat_rotate(t.rot, local)); }

ages_vec3 scaled(const Object& o, ages_vec3 v) { return {v.x * o.scale.x, v.y * o.scale.y, v.z * o.scale.z}; } // AGES-AXIS-OK: per-axis scale

// A node's centre in the body frame (the object's scale applied).
ages_vec3 rest_of(const Object& o, uint32_t node) { return scaled(o, o.asset->view.nodes[node].rest.pos); }
ages_vec3 to_local(const ages_transform& t, ages_vec3 world)
{
    return dmath::quat_rotate(dmath::quat_conjugate(t.rot), dmath::sub(world, t.pos));
}

// Mass and centre of mass (body frame) of a body's members.
void mass_of(const Object& o, const Body& b, float* out_mass, ages_vec3* out_com)
{
    float mass = 0.0f;
    ages_vec3 sum{0.0f, 0.0f, 0.0f};
    for (uint32_t m : b.members) {
        const ages_destruct_node& n = o.asset->view.nodes[m];
        mass += n.mass;
        sum = dmath::add(sum, dmath::scale(rest_of(o, m), n.mass));
    }
    *out_mass = mass * o.volume_scale;
    if (mass > 0.0f) *out_com = dmath::scale(sum, 1.0f / mass);
    else *out_com = b.members.empty() ? ages_vec3{0.0f, 0.0f, 0.0f} : rest_of(o, b.members[0]);
}

ages_destruct_op make_op(const World& w, const Object& o, const Body& b, int32_t kind)
{
    ages_destruct_op op{};
    op.kind = kind;
    op.type = b.type;
    op.body.id = b.id;
    op.object.id = o.id;
    op.transform = b.transform;
    op.linear_velocity = b.linear_velocity;
    op.angular_velocity = b.angular_velocity;
    (void)w;
    op.shape_count = b.shape_nodes.size();
    mass_of(o, b, &op.mass, &op.center_of_mass);
    op.flags = o.flags & AGES_DESTRUCT_OBJECT_SLEEPING;
    op.user = o.user;
    return op;
}

ages_destruct_event make_event(const Object& o, const Body& b, int32_t kind, uint32_t node, float strain)
{
    ages_destruct_event e{};
    e.kind = kind;
    e.node = node;
    e.object.id = o.id;
    e.body.id = b.id;
    const ages_destruct_node& n = o.asset->view.nodes[node];
    e.level = n.level;
    e.position = to_world(b.transform, rest_of(o, node));
    e.strain = strain;
    e.velocity = b.linear_velocity;
    e.mass = n.mass * o.volume_scale;
    return e;
}

// Marks `node` and its subtree as held by body slot `value` - 1 (0 = nobody).
// Walks level by level: in breadth-first order each level of a subtree is a range.
void set_owner(Object& o, uint32_t node, uint32_t value, bool removed)
{
    const ages_destruct_node* nodes = o.asset->view.nodes;
    uint32_t first = node, end = node + 1;
    while (first < end) {
        uint32_t next_first = AGES_DESTRUCT_INDEX_NONE, next_end = 0;
        for (uint32_t i = first; i < end; ++i) {
            o.owner[i] = value;
            if (removed) o.node_flags[i] |= epic::NODE_STATE_REMOVED;
            if (nodes[i].child_count) {
                if (next_first == AGES_DESTRUCT_INDEX_NONE) next_first = nodes[i].first_child;
                next_end = nodes[i].first_child + nodes[i].child_count;
            }
        }
        first = next_first;
        end = next_end;
    }
}

bool body_anchored(const Object& o, const Body& b)
{
    const uint32_t mine = HandlePool::index(b.id) + 1;
    for (uint32_t i = 0; i < o.owner.size(); ++i)
        if (o.owner[i] == mine && (o.node_flags[i] & epic::NODE_STATE_ANCHORED)) return true;
    return false;
}

} // namespace

namespace {

// Concave leaves cooked with convex parts are stood for by one shape per part,
// in shape order while the count fits `limit`.
bool expand_parts(Host host, const ages_destruct_node* nodes, uint32_t limit, Body& b)
{
    uint32_t total = b.shape_nodes.size();
    if (!b.shape_parts.resize(total)) return false;
    for (uint32_t& p : b.shape_parts) p = kWholeHull;
    bool any = false;
    for (uint32_t k = 0; k < b.shape_nodes.size(); ++k) any = any || nodes[b.shape_nodes[k]].hull_part_count >= 2;
    if (!any) return true;
    Array<uint32_t> next_nodes(host), next_members(host), next_parts(host);
    for (uint32_t k = 0; k < b.shape_nodes.size(); ++k) {
        const uint32_t parts = nodes[b.shape_nodes[k]].hull_part_count;
        const bool split = parts >= 2 && total + parts - 1 <= limit;
        if (split) total += parts - 1;
        for (uint32_t p = 0; p < (split ? parts : 1u); ++p)
            if (!next_nodes.push(b.shape_nodes[k]) || !next_members.push(b.shape_members[k]) ||
                !next_parts.push(split ? p : kWholeHull))
                return false;
    }
    b.shape_nodes.swap(next_nodes);
    b.shape_members.swap(next_members);
    b.shape_parts.swap(next_parts);
    return true;
}

} // namespace

// Shapes stand for members; a concave member (its hull over-fills it) is stood
// for by its children, a level at a time while the count fits max_shapes, and a
// concave leaf by its convex parts while they fit.
bool refresh_shapes(const World& w, const Object& o, Body& b)
{
    const ages_destruct_node* nodes = o.asset->view.nodes;
    const uint32_t limit = max_shapes(w);
    b.shape_nodes.clear();
    b.shape_members.clear();
    b.shape_parts.clear();
    b.cluster_hull = b.members.size() > limit;
    if (b.cluster_hull) return b.shape_nodes.push(b.cluster_node) && b.shape_members.push(0) && b.shape_parts.push(kWholeHull);
    for (uint32_t i = 0; i < b.members.size(); ++i)
        if (!b.shape_nodes.push(b.members[i]) || !b.shape_members.push(i)) return false;
    Array<uint32_t> next_nodes(w.host), next_members(w.host);
    for (;;) {
        next_nodes.clear();
        next_members.clear();
        bool grew = false;
        for (uint32_t k = 0; k < b.shape_nodes.size(); ++k) {
            const ages_destruct_node& n = nodes[b.shape_nodes[k]];
            if ((n.flags & AGES_DESTRUCT_NODE_CONCAVE) && n.child_count) {
                for (uint32_t c = 0; c < n.child_count; ++c)
                    if (!next_nodes.push(n.first_child + c) || !next_members.push(b.shape_members[k])) return false;
                grew = true;
            } else if (!next_nodes.push(b.shape_nodes[k]) || !next_members.push(b.shape_members[k])) {
                return false;
            }
        }
        if (!grew || next_nodes.size() > limit) return expand_parts(w.host, nodes, limit, b);
        b.shape_nodes.swap(next_nodes);
        b.shape_members.swap(next_members);
    }
}

namespace {

Body* new_body(World& w, Object& o, uint32_t cluster_node)
{
    const uint64_t id = w.body_ids.alloc();
    if (id == AGES_NULL_ID) return nullptr;
    Body* b = w.host.create<Body>(w.host);
    const uint32_t slot = HandlePool::index(id);
    if (!b || (slot >= w.bodies.size() && !w.bodies.resize(slot + 1))) {
        w.host.destroy(b);
        w.body_ids.free(id);
        return nullptr;
    }
    b->id = id;
    b->object = o.id;
    b->cluster_node = cluster_node;
    b->transform = o.transform;
    b->born = w.next_born++;
    w.bodies[slot] = b;
    ++o.body_count;
    return b;
}

void free_body(World& w, Body* b)
{
    w.bodies[HandlePool::index(b->id)] = nullptr;
    w.body_ids.free(b->id);
    w.host.destroy(b);
}

// Drops every queued op of the body. A body the host never heard of is freed
// now; otherwise BODY_DESTROY is queued and the handle lives until it is drained.
ages_result kill_body(World& w, Object& o, Body* b)
{
    bool unseen = false;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < w.ops.size(); ++i) {
        const ages_destruct_op op = w.ops[i];
        if (op.body.id == b->id) {
            if (op.kind == AGES_DESTRUCT_OP_BODY_CREATE) unseen = true;
            continue;
        }
        w.ops[kept++] = op;
    }
    w.ops.resize(kept);
    --o.body_count;
    // No node may keep naming this slot: it will be reused.
    for (uint32_t& slot : o.owner)
        if (slot == HandlePool::index(b->id) + 1) slot = 0;
    if (unseen) {
        free_body(w, b);
        return AGES_OK;
    }
    ages_destruct_op op{};
    op.kind = AGES_DESTRUCT_OP_BODY_DESTROY;
    op.type = b->type;
    op.body.id = b->id;
    op.object.id = o.id;
    op.user = o.user;
    b->members.clear();
    b->object = 0;                    // dead: queries and input now skip it
    b->dirty = false;
    return w.ops.push(op) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
}

Body* live_body(const World& w, uint64_t id)
{
    Body* b = w.body(id);
    return b && b->object ? b : nullptr;
}

struct StepBuffers {
    explicit StepBuffers(Host h) : out(h), scratch(h), islands(h), ids(h) {}
    Array<uint32_t> out, scratch;
    Array<epic::Island> islands;
    Array<uint64_t> ids;
    float inverse_dt = 1.0f;
    const uint8_t* forced = nullptr;  // object_release: release exactly the marked nodes
    ages_vec3 impulse{0.0f, 0.0f, 0.0f};
};

ages_result break_body(World& w, Body* b, StepBuffers& buf, uint32_t* released_this_step)
{
    Object* o = w.object(b->object);
    if (!o) return AGES_OK;
    const epic::Asset& asset = o->asset->view;
    const uint32_t n = b->members.size();
    if (!n) return AGES_OK;
    const bool forced = buf.forced != nullptr;
    if ((o->flags & AGES_DESTRUCT_OBJECT_REPLICA) && !forced) { // a client's copy breaks only when told
        for (uint32_t m : b->members) o->impulse[m] = o->strain[m] = o->damage[m] = 0.0f;
        b->dirty = false;
        return AGES_OK;
    }
    uint32_t budget = 0;
    if (forced) {
    } else if (w.desc.max_releases_per_step) {
        if (*released_this_step >= w.desc.max_releases_per_step) return AGES_OK; // stays dirty
        budget = w.desc.max_releases_per_step - *released_this_step;
    }
    if (!buf.out.resize(n) || !buf.islands.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    buf.scratch.clear();
    if (!buf.scratch.resize(4 * asset.node_count)) return AGES_ERR_OUT_OF_MEMORY;

    // As 5.9: the strength model compares a force, so contact impulses are divided by dt.
    const float contact_scale = asset.settings->damage_model == AGES_DESTRUCT_DAMAGE_STRENGTH ? buf.inverse_dt : 1.0f;
    if (!forced)
        for (uint32_t m : b->members) {
            if (o->impulse[m] * contact_scale > o->strain[m]) o->strain[m] = o->impulse[m] * contact_scale;
            o->impulse[m] = 0.0f;
        }
    if (!forced) {
        const bool accumulate = (asset.settings->flags & AGES_DESTRUCT_COOK_ACCUMULATE) != 0;
        const float crack = asset.settings->crack_ratio;
        const bool leaf_body = n == 1 && b->members[0] == b->cluster_node;
        for (uint32_t m : b->members) {
            // Hit points: this step's strain adds to the sum, and the sum is what breaks.
            if (accumulate && o->strain[m] > 0.0f) o->wear[m] += o->strain[m];
            if (o->wear[m] > o->strain[m]) o->strain[m] = o->wear[m];
            if (crack > 0.0f && !leaf_body && !(o->node_flags[m] & kNodeCracked) && o->strain[m] > 0.0f) {
                const float threshold = epic::node_threshold(asset, m, o->damage_scale);
                if (o->strain[m] >= crack * threshold && o->strain[m] < threshold) {
                    o->node_flags[m] |= kNodeCracked;
                    if (!w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_CRACKED, m, o->strain[m])))
                        return AGES_ERR_OUT_OF_MEMORY;
                }
            }
        }
    }
    epic::NodeState state{o->node_flags.data(), o->damage.data(), o->strain.data()};
    const epic::BreakParams params{o->damage_scale, asset.settings->break_factor, asset.settings->shock_factor,
                                   asset.settings->flags, budget, b->severed, buf.forced};
    const uint32_t island_count = epic::evaluate_cluster(asset, state, b->cluster_node, b->members.data(), n, params,
                                                         buf.out.data(), buf.islands.data(), buf.scratch.data());
    bool released = false, pending = false;
    for (uint32_t k = 0; k < island_count; ++k)
        if (buf.islands[k].flags & epic::ISLAND_RELEASED) released = true;
    float peak = 0.0f;
    if (!forced) { // a forced release leaves strain and damage for the next step
        for (uint32_t m : b->members) {
            if (o->strain[m] > peak) peak = o->strain[m];
            o->strain[m] = 0.0f;
            if (o->damage[m] > 0.0f) pending = true;
        }
        b->dirty = pending;
        b->severed = false;
    }
    if (!released && island_count < 2) return AGES_OK;

    float old_mass;
    ages_vec3 old_com;
    mass_of(*o, *b, &old_mass, &old_com);
    const ages_vec3 old_com_world = to_world(b->transform, old_com);
    const ages_vec3 v = b->linear_velocity, av = b->angular_velocity;
    const auto velocity_at = [&](ages_vec3 com) {
        return dmath::add(v, dmath::cross(av, dmath::sub(to_world(b->transform, com), old_com_world)));
    };

    uint32_t keeper = AGES_DESTRUCT_INDEX_NONE, releases = 0;
    for (uint32_t k = 0; k < island_count; ++k) {
        const epic::Island island = buf.islands[k];
        const bool is_release = (island.flags & epic::ISLAND_RELEASED) != 0;
        if (!is_release && keeper == AGES_DESTRUCT_INDEX_NONE) {
            keeper = k;
            continue;
        }
        const uint32_t node = buf.out[island.first];
        Body* c = new_body(w, *o, is_release ? node : b->cluster_node);
        if (!c) return AGES_ERR_OUT_OF_MEMORY;
        const ages_destruct_node& info = asset.nodes[node];
        if (is_release && info.child_count) {
            for (uint32_t i = 0; i < info.child_count; ++i)
                if (!c->members.push(info.first_child + i)) return AGES_ERR_OUT_OF_MEMORY;
        } else if (!c->members.append(buf.out.data() + island.first, island.count)) {
            return AGES_ERR_OUT_OF_MEMORY;
        }
        c->type = (island.flags & epic::ISLAND_ANCHORED) ? AGES_DESTRUCT_BODY_KINEMATIC : AGES_DESTRUCT_BODY_DYNAMIC;
        c->transform = b->transform;
        c->state_flags = b->state_flags & ~AGES_DESTRUCT_STATE_SLEEPING;
        // A released cluster is one island whose members are its children.
        const uint32_t slot = HandlePool::index(c->id) + 1;
        if (is_release) set_owner(*o, node, slot, false);
        else
            for (uint32_t m : c->members) set_owner(*o, m, slot, false);
        float mass;
        ages_vec3 com;
        mass_of(*o, *c, &mass, &com);
        if (c->type == AGES_DESTRUCT_BODY_DYNAMIC) {
            c->linear_velocity = velocity_at(com);
            c->angular_velocity = av;
            if (is_release && forced && mass > 0.0f)
                c->linear_velocity = dmath::add(c->linear_velocity, dmath::scale(buf.impulse, 1.0f / mass));
        }
        for (uint32_t m : c->members)
            if (o->damage[m] > 0.0f || o->strain[m] > 0.0f) c->dirty = true;
        if (!refresh_shapes(w, *o, *c)) return AGES_ERR_OUT_OF_MEMORY;
        ages_destruct_op op = make_op(w, *o, *c, AGES_DESTRUCT_OP_BODY_CREATE);
        op.parent_body.id = b->id;
        if (!w.ops.push(op)) return AGES_ERR_OUT_OF_MEMORY;
        if (is_release) {
            o->node_flags[node] |= epic::NODE_STATE_RELEASED;
            ++o->released_count;
            ++releases;
            ages_destruct_event e = make_event(*o, *c, AGES_DESTRUCT_EVENT_BREAK, node, peak);
            if (forced) e.flags = AGES_DESTRUCT_EVENT_FORCED;
            if (!w.events.push(e)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    *released_this_step += releases;
    o->state_flags |= AGES_DESTRUCT_OBJECT_STATE_BROKEN;
    if (n > 1 && releases == n &&
        !w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_CRUMBLE, b->cluster_node, peak)))
        return AGES_ERR_OUT_OF_MEMORY;

    // Give back part of the speed of whatever hit this body.
    if (w.desc.breaking_momentum_keep > 0.0f && !forced) {
        for (uint32_t i = 0; i < w.momentum.size(); ++i) {
            const Momentum& m = w.momentum[i];
            if (m.body != b->id || !m.other_user) continue;
            bool seen = false;
            for (uint32_t j = 0; j < i; ++j)
                if (w.momentum[j].body == b->id && w.momentum[j].other_user == m.other_user) seen = true;
            if (seen) continue;
            ages_destruct_op op{};
            op.kind = AGES_DESTRUCT_OP_OTHER_SET_VELOCITY;
            op.linear_velocity = m.velocity;
            op.user = m.other_user;
            if (!w.ops.push(op)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    if (keeper == AGES_DESTRUCT_INDEX_NONE) return kill_body(w, *o, b);

    const epic::Island island = buf.islands[keeper];
    b->members.clear();
    if (!b->members.append(buf.out.data() + island.first, island.count) || !refresh_shapes(w, *o, *b))
        return AGES_ERR_OUT_OF_MEMORY;
    const int32_t type = (island.flags & epic::ISLAND_ANCHORED) ? AGES_DESTRUCT_BODY_KINEMATIC : AGES_DESTRUCT_BODY_DYNAMIC;
    const bool type_changed = type != b->type;
    b->type = type;
    float mass;
    ages_vec3 com;
    mass_of(*o, *b, &mass, &com);
    if (type == AGES_DESTRUCT_BODY_DYNAMIC) {
        b->linear_velocity = velocity_at(com);
    }
    if (!w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_SHAPES))) return AGES_ERR_OUT_OF_MEMORY;
    if (type_changed && !w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_TYPE))) return AGES_ERR_OUT_OF_MEMORY;
    return AGES_OK;
}

ages_result remove_debris(World& w, float dt, StepBuffers& buf)
{
    buf.ids.clear();
    for (uint32_t i = 0; i < w.body_ids.size(); ++i)
        if (!buf.ids.push(w.body_ids.id_at(i))) return AGES_ERR_OUT_OF_MEMORY;
    for (uint64_t id : buf.ids) {
        Body* b = live_body(w, id);
        if (!b || b->type != AGES_DESTRUCT_BODY_DYNAMIC || b->cull_time >= 0.0f) continue;
        Object* o = w.object(b->object);
        if (!o || (o->flags & AGES_DESTRUCT_OBJECT_NO_REMOVAL)) continue;
        const ages_destruct_cook_desc& s = *o->asset->view.settings;
        if (!s.removal_flags || !(o->node_flags[b->cluster_node] & epic::NODE_STATE_RELEASED)) continue;
        const bool asleep = (b->state_flags & AGES_DESTRUCT_STATE_SLEEPING) ||
                            (s.slow_speed > 0.0f && dmath::length(b->linear_velocity) < s.slow_speed);
        const bool was_waiting = b->removal.removing_time < 0.0f;
        const uint64_t seed = (o->id * 0x9E3779B97F4A7C15ull) ^ (uint64_t(b->cluster_node) << 32) ^ b->members[0];
        b->scale = epic::advance_removal(s, seed, asleep, dt, b->removal);
        const uint32_t node = b->cluster_node;
        if (was_waiting && b->removal.removing_time >= 0.0f &&
            !w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_REMOVAL_BEGIN, node, 0.0f)))
            return AGES_ERR_OUT_OF_MEMORY;
        if (b->scale > 0.0f) continue;
        for (uint32_t m : b->members) set_owner(*o, m, 0, true);
        if (!w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_REMOVED, node, 0.0f))) return AGES_ERR_OUT_OF_MEMORY;
        if (o->body_count == 1) {
            o->state_flags |= AGES_DESTRUCT_OBJECT_STATE_GONE;
            if (!w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_OBJECT_GONE, node, 0.0f))) return AGES_ERR_OUT_OF_MEMORY;
        }
        const ages_result r = kill_body(w, *o, b);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

// Removes a body at once: its pieces are gone (REMOVED, and OBJECT_GONE for the last).
ages_result remove_body(World& w, Object& o, Body* b)
{
    for (uint32_t m : b->members) set_owner(o, m, 0, true);
    if (!w.events.push(make_event(o, *b, AGES_DESTRUCT_EVENT_REMOVED, b->cluster_node, 0.0f))) return AGES_ERR_OUT_OF_MEMORY;
    if (o.body_count == 1) {
        o.state_flags |= AGES_DESTRUCT_OBJECT_STATE_GONE;
        if (!w.events.push(make_event(o, *b, AGES_DESTRUCT_EVENT_OBJECT_GONE, b->cluster_node, 0.0f))) return AGES_ERR_OUT_OF_MEMORY;
    }
    return kill_body(w, o, b);
}

ages_result freeze_body(World& w, Object& o, Body* b)
{
    b->type = AGES_DESTRUCT_BODY_STATIC;
    b->frozen = true;
    b->linear_velocity = b->angular_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
    ++w.culled_total;
    return w.ops.push(make_op(w, o, *b, AGES_DESTRUCT_OP_BODY_SET_TYPE)) &&
                   w.events.push(make_event(o, *b, AGES_DESTRUCT_EVENT_FROZEN, b->cluster_node, 0.0f))
               ? AGES_OK
               : AGES_ERR_OUT_OF_MEMORY;
}

ages_result cull_body(World& w, Object& o, Body* b)
{
    ++w.culled_total;
    if (!(w.budget.removal_duration > 0.0f)) return remove_body(w, o, b);
    b->cull_time = b->cull_duration = w.budget.removal_duration;
    return w.events.push(make_event(o, *b, AGES_DESTRUCT_EVENT_REMOVAL_BEGIN, b->cluster_node, 0.0f)) ? AGES_OK
                                                                                                       : AGES_ERR_OUT_OF_MEMORY;
}

// The budget (ages_destruct_budget_desc), after removal timers. Debris is every
// dynamic body of a broken object; intact objects are never touched.
ages_result apply_budget(World& w, float dt, StepBuffers& buf)
{
    if (!w.budget.size) return AGES_OK;
    const ages_destruct_budget_desc& g = w.budget;
    buf.ids.clear();
    for (uint32_t i = 0; i < w.body_ids.size(); ++i)
        if (!buf.ids.push(w.body_ids.id_at(i))) return AGES_ERR_OUT_OF_MEMORY;
    struct Live {
        uint64_t born, id;
    };
    Array<Live> live(w.host);
    for (uint64_t id : buf.ids) {
        Body* b = live_body(w, id);
        if (!b) continue;
        Object* o = w.object(b->object);
        if (!o) continue;
        ages_result r = AGES_OK;
        if (b->cull_time >= 0.0f) {
            b->cull_time -= dt;
            if (b->cull_time <= 0.0f) r = remove_body(w, *o, b);
        } else if (b->type == AGES_DESTRUCT_BODY_DYNAMIC && (o->state_flags & AGES_DESTRUCT_OBJECT_STATE_BROKEN)) {
            b->asleep_time = (b->state_flags & AGES_DESTRUCT_STATE_SLEEPING) ? b->asleep_time + dt : 0.0f;
            float volume = 0.0f;
            for (uint32_t m : b->members) volume += o->asset->view.nodes[m].volume;
            volume *= o->volume_scale;
            if (g.freeze_after_sleep > 0.0f && b->asleep_time >= g.freeze_after_sleep) r = freeze_body(w, *o, b);
            else if (g.min_volume > 0.0f && b->asleep_time > 0.0f && volume < g.min_volume) r = cull_body(w, *o, b);
            else if (!live.push(Live{b->born, id})) r = AGES_ERR_OUT_OF_MEMORY;
        }
        if (r != AGES_OK) return r;
    }
    if (!g.max_dynamic_bodies || live.size() <= g.max_dynamic_bodies) return AGES_OK;
    build::sort(live.data(), live.size(), [](const Live& a, const Live& c) { return a.born < c.born; });
    const uint32_t over = live.size() - g.max_dynamic_bodies;
    for (uint32_t k = 0; k < over; ++k) {
        Body* b = live_body(w, live[k].id);
        Object* o = b ? w.object(b->object) : nullptr;
        if (!o) continue;
        const ages_result r = (g.flags & AGES_DESTRUCT_BUDGET_FREEZE_OVER_CAP) ? freeze_body(w, *o, b) : cull_body(w, *o, b);
        if (r != AGES_OK) return r;
    }
    return AGES_OK;
}

// A cluster-hull shape stands for every member: give the contact to the members
// whose bounds hold the point, else to the nearest.
void hit_cluster_hull(Object& o, const Body& b, ages_vec3 world, float impulse)
{
    const epic::Asset& asset = o.asset->view;
    const ages_vec3 local = to_local(b.transform, world);
    // Back to collection space: bounds and rests are stored unscaled.
    const ages_vec3 p{local.x / o.scale.x, local.y / o.scale.y, local.z / o.scale.z}; // AGES-AXIS-OK: per-axis scale
    const float grow = 0.01f * asset.nodes[b.cluster_node].diameter;
    uint32_t nearest = b.members[0];
    float nearest_d = -1.0f;
    bool any = false;
    for (uint32_t m : b.members) {
        const ages_destruct_node& n = asset.nodes[m];
        const ages_vec3 lo = n.bounds_min, hi = n.bounds_max;
        if (p.x >= lo.x - grow && p.x <= hi.x + grow && p.y >= lo.y - grow && p.y <= hi.y + grow && // AGES-AXIS-OK: bounds
            p.z >= lo.z - grow && p.z <= hi.z + grow) { // AGES-AXIS-OK: bounds
            o.impulse[m] += impulse;
            any = true;
        }
        const float d = dmath::distance_sq(p, n.rest.pos);
        if (nearest_d < 0.0f || d < nearest_d) {
            nearest = m;
            nearest_d = d;
        }
    }
    if (!any) o.impulse[nearest] += impulse;
}

} // namespace

World::World(Host h, const ages_destruct_world_desc& d)
    : host(h), desc(d), object_ids(h, AGES_DESTRUCT_MAX_OBJECTS), body_ids(h), objects(h), bodies(h), ops(h), events(h),
      momentum(h)
{
}

World::~World()
{
    for (Body* b : bodies) host.destroy(b);
    for (Object* o : objects) {
        if (!o) continue;
        --o->asset->users;
        host.destroy(o);
    }
}

Object* World::object(uint64_t id) const { return object_ids.valid(id) ? objects[HandlePool::index(id)] : nullptr; }
Body* World::body(uint64_t id) const { return body_ids.valid(id) ? bodies[HandlePool::index(id)] : nullptr; }

ages_result object_create(World& w, AssetData& asset, const ages_destruct_object_desc& d, ages_destruct_object* out)
{
    if (!finite_transform(d.transform) || !finite(d.damage_scale) || d.damage_scale < 0.0f) return AGES_ERR_INVALID_ARG;
    const ages_vec3 scale = d.transform.scale;
    if (!finite3(scale) || !(scale.x > 0.0f) || !(scale.y > 0.0f) || !(scale.z > 0.0f)) return AGES_ERR_INVALID_ARG; // AGES-AXIS-OK: per-axis scale
    const uint64_t id = w.object_ids.alloc();
    if (id == AGES_NULL_ID) return AGES_DESTRUCT_ERR_TOO_MANY;
    Object* o = w.host.create<Object>(w.host);
    const uint32_t slot = HandlePool::index(id);
    const uint32_t n = asset.view.node_count;
    if (!o || !o->node_flags.resize(n) || !o->damage.resize(n) || !o->strain.resize(n) || !o->impulse.resize(n) ||
        !o->wear.resize(n) ||
        !o->owner.resize(n) || (slot >= w.objects.size() && !w.objects.resize(slot + 1))) {
        w.host.destroy(o);
        w.object_ids.free(id);
        return AGES_ERR_OUT_OF_MEMORY;
    }
    o->id = id;
    o->asset_id = d.asset_id;
    o->asset = &asset;
    o->user = d.user;
    o->flags = d.flags;
    o->damage_scale = d.damage_scale > 0.0f ? d.damage_scale : 1.0f;
    o->transform = d.transform;
    o->transform.rot = dmath::quat_normalize(d.transform.rot);
    o->transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
    o->scale = scale;
    o->volume_scale = scale.x * scale.y * scale.z; // AGES-AXIS-OK: per-axis scale
    for (uint32_t i = 0; i < n; ++i)
        if (asset.view.nodes[i].flags & AGES_DESTRUCT_NODE_ANCHORED) o->node_flags[i] = epic::NODE_STATE_ANCHORED;
    ++asset.users;
    w.objects[slot] = o;

    Body* b = new_body(w, *o, 0);
    if (!b) return AGES_ERR_OUT_OF_MEMORY;
    const ages_destruct_node& root = asset.view.nodes[0];
    if (!root.child_count) {
        if (!b->members.push(0)) return AGES_ERR_OUT_OF_MEMORY;
        set_owner(*o, 0, HandlePool::index(b->id) + 1, false);
    } else {
        for (uint32_t i = 0; i < root.child_count; ++i) {
            if (!b->members.push(root.first_child + i)) return AGES_ERR_OUT_OF_MEMORY;
            set_owner(*o, root.first_child + i, HandlePool::index(b->id) + 1, false);
        }
    }
    const bool anchored = (d.flags & AGES_DESTRUCT_OBJECT_ANCHORED) || (o->node_flags[0] & epic::NODE_STATE_ANCHORED) ||
                          body_anchored(*o, *b);
    b->type = anchored ? AGES_DESTRUCT_BODY_KINEMATIC : AGES_DESTRUCT_BODY_DYNAMIC;
    if (d.flags & AGES_DESTRUCT_OBJECT_SLEEPING) b->state_flags = AGES_DESTRUCT_STATE_SLEEPING;
    if (!refresh_shapes(w, *o, *b) || !w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_CREATE))) return AGES_ERR_OUT_OF_MEMORY;
    out->id = id;
    return AGES_OK;
}

ages_result object_destroy(World& w, ages_destruct_object object)
{
    Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    ages_result result = AGES_OK;
    for (uint32_t slot = 0; slot < w.bodies.size(); ++slot) {
        Body* b = w.bodies[slot];
        if (b && b->object == o->id) {
            const ages_result r = kill_body(w, *o, b);
            if (r != AGES_OK) result = r;
        }
    }
    --o->asset->users;
    w.objects[HandlePool::index(o->id)] = nullptr;
    w.object_ids.free(object.id);
    w.host.destroy(o);
    return result;
}

ages_result object_info(const World& w, ages_destruct_object object, ages_destruct_object_info* out)
{
    const Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    *out = ages_destruct_object_info{};
    out->size = sizeof(ages_destruct_object_info);
    out->version = AGES_DESTRUCT_OBJECT_INFO_VERSION;
    out->flags = o->state_flags;
    out->node_count = o->asset->view.node_count;
    out->body_count = o->body_count;
    out->released_count = o->released_count;
    out->asset_id = o->asset_id;
    return AGES_OK;
}

ages_result body_info(const World& w, ages_destruct_body body, ages_destruct_body_info* out)
{
    const Body* b = live_body(w, body.id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    *out = ages_destruct_body_info{};
    out->size = sizeof(ages_destruct_body_info);
    out->version = AGES_DESTRUCT_BODY_INFO_VERSION;
    out->object.id = b->object;
    out->type = b->type;
    out->cluster_node = b->cluster_node;
    out->shape_count = b->shape_nodes.size();
    out->transform = b->transform;
    return AGES_OK;
}

ages_result body_shapes(const World& w, ages_destruct_body body, ages_destruct_body_shape* out, uint32_t capacity,
                        uint32_t* out_count)
{
    const Body* b = live_body(w, body.id);
    if (!b) return AGES_ERR_INVALID_HANDLE;
    const Object* o = w.object(b->object);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    const uint32_t count = b->shape_nodes.size();
    *out_count = count;
    for (uint32_t i = 0; i < count && i < capacity; ++i) {
        const uint32_t node = b->shape_nodes[i];
        out[i] = ages_destruct_body_shape{};
        out[i].node = node;
        out[i].flags = b->cluster_hull ? AGES_DESTRUCT_SHAPE_CLUSTER_HULL : 0u;
        if (b->shape_parts[i] != kWholeHull)
            out[i].flags |= AGES_DESTRUCT_SHAPE_PART_HULL | (b->shape_parts[i] << AGES_DESTRUCT_SHAPE_PART_SHIFT);
        out[i].local = o->asset->view.nodes[node].rest;
        out[i].local.pos = rest_of(*o, node);
        out[i].local.scale = o->scale;
    }
    return capacity < count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result set_body_states(World& w, const ages_destruct_body_state* states, uint32_t count)
{
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_destruct_body_state& s = states[i];
        Body* b = live_body(w, s.body.id);
        if (!b) continue;
        if (!finite_transform(s.transform) || !finite3(s.linear_velocity) || !finite3(s.angular_velocity)) {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        b->transform = s.transform;
        b->transform.rot = dmath::quat_normalize(s.transform.rot);
        b->transform.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        b->linear_velocity = s.linear_velocity;
        b->angular_velocity = s.angular_velocity;
        b->state_flags = s.flags;
    }
    return result;
}

ages_result add_contacts(World& w, const ages_destruct_contact* contacts, uint32_t count)
{
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_destruct_contact& c = contacts[i];
        Body* b = live_body(w, c.body.id);
        if (!b || b->members.empty()) continue;
        Object* o = w.object(b->object);
        if (!o || (o->flags & (AGES_DESTRUCT_OBJECT_NO_IMPACT | AGES_DESTRUCT_OBJECT_REPLICA))) continue;
        if (!finite3(c.position) || !finite(c.impulse) || !finite3(c.other_velocity)) {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        if (c.impulse <= 0.0f || c.impulse < w.desc.min_impulse) continue;
        if (b->cluster_hull) hit_cluster_hull(*o, *b, c.position, c.impulse);
        else if (c.shape < b->shape_members.size()) o->impulse[b->members[b->shape_members[c.shape]]] += c.impulse;
        else {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        b->dirty = true;
        if (w.desc.breaking_momentum_keep > 0.0f && !w.momentum.push(Momentum{b->id, c.other_user, c.other_velocity, 0}))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    return result;
}

ages_result apply_strain(World& w, const ages_destruct_strain* strains, uint32_t count)
{
    ages_result result = AGES_OK;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_destruct_strain& s = strains[i];
        if (!finite3(s.position) || !finite(s.radius) || !finite(s.strain) || (s.flags & ~AGES_DESTRUCT_STRAIN_ACCUMULATE)) {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        for (uint32_t k = 0; k < w.body_ids.size(); ++k) {
            Body* b = live_body(w, w.body_ids.id_at(k));
            if (!b || (s.body.id && b->id != s.body.id) || (s.object.id && b->object != s.object.id)) continue;
            Object* o = w.object(b->object);
            if (!o) continue;
            for (uint32_t m : b->members) {
                if (s.node != AGES_DESTRUCT_INDEX_NONE) {
                    if (m != s.node) continue;
                } else {
                    const ages_vec3 p = to_world(b->transform, rest_of(*o, m));
                    if (dmath::distance_sq(p, s.position) > s.radius * s.radius) continue;
                }
                if (s.flags & AGES_DESTRUCT_STRAIN_ACCUMULATE) {
                    if (s.strain > 0.0f) o->wear[m] += s.strain;
                } else if (s.strain > o->strain[m]) {
                    o->strain[m] = s.strain;
                }
                b->dirty = true;
            }
        }
    }
    return result;
}

namespace {

bool field_valid(const ages_destruct_field_node* nodes, uint32_t count)
{
    if (!count || count > AGES_DESTRUCT_MAX_FIELD_NODES) return false;
    for (uint32_t k = 0; k < count; ++k) {
        const ages_destruct_field_node& n = nodes[k];
        if (n.type < AGES_DESTRUCT_FIELD_UNIFORM_SCALAR || n.type > AGES_DESTRUCT_FIELD_CULL) return false;
        if (n.child_a < -1 || n.child_a >= int32_t(k) || n.child_b < -1 || n.child_b >= int32_t(k)) return false;
        if (!finite3(n.position) || !finite(n.radius) || !finite3(n.vector) || !finite(n.magnitude) ||
            !finite(n.min_range) || !finite(n.max_range) || !finite(n.default_value))
            return false;
        // Operand types: sums take two of their own type, cull takes a scalar mask.
        if (n.type == AGES_DESTRUCT_FIELD_SUM_SCALAR || n.type == AGES_DESTRUCT_FIELD_SUM_VECTOR) {
            const bool vector = n.type == AGES_DESTRUCT_FIELD_SUM_VECTOR;
            if (n.child_a < 0 || n.child_b < 0) return false;
            if (epic::field_is_vector(nodes, uint32_t(n.child_a) + 1) != vector ||
                epic::field_is_vector(nodes, uint32_t(n.child_b) + 1) != vector)
                return false;
        }
        if (n.type == AGES_DESTRUCT_FIELD_CULL &&
            (n.child_a < 0 || n.child_b < 0 || epic::field_is_vector(nodes, uint32_t(n.child_b) + 1)))
            return false;
    }
    return true;
}

// The expression of a command, or null when it is malformed.
const ages_destruct_field_node* field_nodes(const ages_destruct_field_cmd& cmd, uint32_t* out_count)
{
    if (!cmd.nodes.data || cmd.nodes.stride != sizeof(ages_destruct_field_node) ||
        cmd.nodes.count > AGES_DESTRUCT_MAX_FIELD_NODES)
        return nullptr;
    const auto* nodes = static_cast<const ages_destruct_field_node*>(cmd.nodes.data);
    *out_count = uint32_t(cmd.nodes.count);
    return field_valid(nodes, *out_count) ? nodes : nullptr;
}

} // namespace

ages_result field_sample(const ages_destruct_field_batch& batch, uint32_t begin, uint32_t end)
{
    if (!batch.cmd) return AGES_ERR_INVALID_ARG;
    uint32_t node_count = 0;
    const ages_destruct_field_node* nodes = field_nodes(*batch.cmd, &node_count);
    if (!nodes) return AGES_ERR_INVALID_ARG;
    const bool vector = epic::field_is_vector(nodes, node_count);
    const uint32_t floats = vector ? 3u : 1u;
    if (begin > end || end > batch.positions.count || end > batch.out.count || (begin < end &&
        (!batch.positions.data || !batch.out.data || batch.positions.stride < sizeof(ages_vec3) ||
         batch.out.stride < floats * sizeof(float))))
        return AGES_ERR_INVALID_ARG;
    constexpr uint32_t kChunk = 16;
    float scratch[AGES_DESTRUCT_MAX_FIELD_NODES * kChunk * 3];
    float out[kChunk * 3];
    ages_vec3 positions[kChunk];
    for (uint32_t first = begin; first < end; first += kChunk) {
        const uint32_t n = end - first < kChunk ? end - first : kChunk;
        for (uint32_t i = 0; i < n; ++i)
            memcpy(&positions[i], static_cast<const uint8_t*>(batch.positions.data) + size_t(first + i) * batch.positions.stride,
                   sizeof(ages_vec3));
        epic::evaluate_field(nodes, node_count, batch.cmd->seed, positions, n, out, scratch, first);
        for (uint32_t i = 0; i < n; ++i)
            memcpy(static_cast<uint8_t*>(batch.out.data) + size_t(first + i) * batch.out.stride, &out[i * floats],
                   floats * sizeof(float));
    }
    return AGES_OK;
}

ages_result apply_field(World& w, const ages_destruct_field_cmd& cmd)
{
    if (cmd.target < AGES_DESTRUCT_TARGET_STRAIN || cmd.target > AGES_DESTRUCT_TARGET_RELEASE_ANCHOR) return AGES_ERR_INVALID_ARG;
    uint32_t node_count = 0;
    const ages_destruct_field_node* nodes = field_nodes(cmd, &node_count);
    if (!nodes) return AGES_ERR_INVALID_ARG;
    const bool vector = epic::field_is_vector(nodes, node_count);
    const bool wants_vector = cmd.target == AGES_DESTRUCT_TARGET_LINEAR_VELOCITY ||
                              cmd.target == AGES_DESTRUCT_TARGET_ANGULAR_VELOCITY ||
                              cmd.target == AGES_DESTRUCT_TARGET_LINEAR_IMPULSE;
    if (vector != wants_vector) return AGES_ERR_INVALID_ARG;
    if (cmd.object.id && !w.object(cmd.object.id)) return AGES_ERR_INVALID_HANDLE;

    // Per-body targets sample the centre of mass; per-node targets each member.
    const bool per_body = wants_vector;
    Array<float> scratch(w.host), out(w.host);
    Array<ages_vec3> positions(w.host);
    Array<uint64_t> ids(w.host);
    Array<uint32_t> kept(w.host);
    for (uint32_t k = 0; k < w.body_ids.size(); ++k)
        if (!ids.push(w.body_ids.id_at(k))) return AGES_ERR_OUT_OF_MEMORY;
    uint32_t sample = 0; // running over the bodies, so random values differ between them
    for (uint64_t id : ids) {
        Body* b = live_body(w, id);
        if (!b || b->members.empty() || (cmd.object.id && b->object != cmd.object.id)) continue;
        Object* o = w.object(b->object);
        if (!o) continue;
        positions.clear();
        if (per_body) {
            float mass;
            ages_vec3 com;
            mass_of(*o, *b, &mass, &com);
            if (!positions.push(to_world(b->transform, com))) return AGES_ERR_OUT_OF_MEMORY;
        } else {
            for (uint32_t m : b->members)
                if (!positions.push(to_world(b->transform, rest_of(*o, m)))) return AGES_ERR_OUT_OF_MEMORY;
        }
        const uint32_t count = positions.size();
        if (!out.resize(count * 3) || !scratch.resize(node_count * count * 3)) return AGES_ERR_OUT_OF_MEMORY;
        epic::evaluate_field(nodes, node_count, cmd.seed, positions.data(), count, out.data(), scratch.data(), sample);
        sample += count;

        if (per_body) {
            const ages_vec3 value{out[0], out[1], out[2]};
            if (b->type != AGES_DESTRUCT_BODY_DYNAMIC || dmath::length_sq(value) == 0.0f) continue;
            const bool impulse = cmd.target == AGES_DESTRUCT_TARGET_LINEAR_IMPULSE;
            if (cmd.target == AGES_DESTRUCT_TARGET_LINEAR_VELOCITY) b->linear_velocity = dmath::add(b->linear_velocity, value);
            if (cmd.target == AGES_DESTRUCT_TARGET_ANGULAR_VELOCITY) b->angular_velocity = dmath::add(b->angular_velocity, value);
            ages_destruct_op op =
                make_op(w, *o, *b, impulse ? AGES_DESTRUCT_OP_BODY_IMPULSE : AGES_DESTRUCT_OP_BODY_SET_VELOCITY);
            if (impulse) {
                op.linear_velocity = value;
                op.angular_velocity = ages_vec3{0.0f, 0.0f, 0.0f};
            }
            if (!w.ops.push(op)) return AGES_ERR_OUT_OF_MEMORY;
        } else if (cmd.target == AGES_DESTRUCT_TARGET_STRAIN) {
            if (o->flags & AGES_DESTRUCT_OBJECT_REPLICA) continue;
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t m = b->members[i];
                if (out[i] > o->strain[m]) {
                    o->strain[m] = out[i];
                    b->dirty = true;
                }
            }
        } else if (cmd.target == AGES_DESTRUCT_TARGET_KILL) {
            kept.clear();
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t m = b->members[i];
                if (out[i] > 0.0f) set_owner(*o, m, 0, true);
                else if (!kept.push(m)) return AGES_ERR_OUT_OF_MEMORY;
            }
            if (kept.size() == count) continue;
            if (kept.empty()) {
                if (!w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_REMOVED, b->cluster_node, 0.0f)))
                    return AGES_ERR_OUT_OF_MEMORY;
                if (o->body_count == 1) {
                    o->state_flags |= AGES_DESTRUCT_OBJECT_STATE_GONE;
                    if (!w.events.push(make_event(*o, *b, AGES_DESTRUCT_EVENT_OBJECT_GONE, b->cluster_node, 0.0f)))
                        return AGES_ERR_OUT_OF_MEMORY;
                }
                const ages_result r = kill_body(w, *o, b);
                if (r != AGES_OK) return r;
                continue;
            }
            b->members.clear();
            if (!b->members.append(kept.data(), kept.size()) || !refresh_shapes(w, *o, *b)) return AGES_ERR_OUT_OF_MEMORY;
            b->dirty = b->severed = true;
            if (!w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_SHAPES))) return AGES_ERR_OUT_OF_MEMORY;
        } else {
            const bool anchor = cmd.target == AGES_DESTRUCT_TARGET_ANCHOR;
            bool touched = false;
            for (uint32_t i = 0; i < count; ++i) {
                if (!(out[i] > 0.0f)) continue;
                const uint32_t m = b->members[i];
                if (anchor) o->node_flags[m] |= epic::NODE_STATE_ANCHORED;
                else o->node_flags[m] &= uint8_t(~epic::NODE_STATE_ANCHORED);
                touched = true;
            }
            // An untouched body keeps its type: OBJECT_ANCHORED ones have no anchored node.
            // A body the budget froze stays static.
            if (!touched || b->frozen) continue;
            const int32_t type = body_anchored(*o, *b) ? AGES_DESTRUCT_BODY_KINEMATIC : AGES_DESTRUCT_BODY_DYNAMIC;
            if (type == b->type) continue;
            b->type = type;
            if (!w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_TYPE))) return AGES_ERR_OUT_OF_MEMORY;
        }
    }
    return AGES_OK;
}

ages_result step(World& w, float dt)
{
    if (!(dt > 0.0f) || !finite(dt)) return AGES_ERR_INVALID_ARG;
    StepBuffers buf(w.host);
    buf.inverse_dt = 1.0f / dt;
    // Snapshot: bodies born in this step are evaluated in the next one.
    for (uint32_t i = 0; i < w.body_ids.size(); ++i) {
        const Body* b = live_body(w, w.body_ids.id_at(i));
        if (b && b->dirty && !buf.ids.push(b->id)) return AGES_ERR_OUT_OF_MEMORY;
    }
    uint32_t released = 0;
    for (uint64_t id : buf.ids) {
        Body* b = live_body(w, id);
        if (!b) continue;
        const ages_result r = break_body(w, b, buf, &released);
        if (r != AGES_OK) return r;
    }
    w.momentum.clear();
    const ages_result r = remove_debris(w, dt, buf);
    return r != AGES_OK ? r : apply_budget(w, dt, buf);
}

ages_result release_nodes(World& w, const ages_destruct_release_desc& d)
{
    Object* o = w.object(d.object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    if (!finite3(d.impulse) || (d.nodes.count && (!d.nodes.data || d.nodes.stride < sizeof(uint32_t))) ||
        (d.flags & ~AGES_DESTRUCT_RELEASE_CRACK))
        return AGES_ERR_INVALID_ARG;
    const epic::Asset& asset = o->asset->view;
    const uint32_t n = asset.node_count;
    if (d.flags & AGES_DESTRUCT_RELEASE_CRACK) {
        // Mark only; the pieces stay where they are.
        for (uint64_t i = 0; i < d.nodes.count; ++i) {
            uint32_t node;
            memcpy(&node, static_cast<const uint8_t*>(d.nodes.data) + size_t(i) * d.nodes.stride, sizeof(node));
            if (node >= n) return AGES_ERR_INVALID_ARG;
        }
        for (uint64_t i = 0; i < d.nodes.count; ++i) {
            uint32_t node;
            memcpy(&node, static_cast<const uint8_t*>(d.nodes.data) + size_t(i) * d.nodes.stride, sizeof(node));
            if (o->node_flags[node] & (kNodeCracked | epic::NODE_STATE_RELEASED | epic::NODE_STATE_REMOVED)) continue;
            const uint32_t slot = o->owner[node];
            const Body* b = slot ? w.bodies[slot - 1] : nullptr;
            if (!b) continue;
            o->node_flags[node] |= kNodeCracked;
            ages_destruct_event e = make_event(*o, *b, AGES_DESTRUCT_EVENT_CRACKED, node, 0.0f);
            e.flags = AGES_DESTRUCT_EVENT_FORCED;
            if (!w.events.push(e)) return AGES_ERR_OUT_OF_MEMORY;
        }
        return AGES_OK;
    }
    Array<uint8_t> want(w.host);
    if (!want.resize(n)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint64_t i = 0; i < d.nodes.count; ++i) {
        uint32_t node;
        memcpy(&node, static_cast<const uint8_t*>(d.nodes.data) + size_t(i) * d.nodes.stride, sizeof(node));
        if (node >= n) return AGES_ERR_INVALID_ARG;
        // The node and every ancestor still holding it (the root is never released).
        for (uint32_t x = node; asset.nodes[x].parent != AGES_DESTRUCT_INDEX_NONE; x = asset.nodes[x].parent) {
            if (o->node_flags[x] & (epic::NODE_STATE_RELEASED | epic::NODE_STATE_REMOVED)) break;
            want[x] = 1;
        }
    }
    StepBuffers buf(w.host);
    buf.forced = want.data();
    buf.impulse = d.impulse;
    uint32_t released = 0;
    // A pass releases one level; parents come out first, their children next pass.
    for (uint32_t pass = 0; pass <= AGES_DESTRUCT_MAX_LEVELS; ++pass) {
        buf.ids.clear();
        for (uint32_t k = 0; k < w.body_ids.size(); ++k) {
            const Body* b = live_body(w, w.body_ids.id_at(k));
            if (!b || b->object != o->id) continue;
            bool any = false;
            for (uint32_t m : b->members)
                if (want[m] && !(o->node_flags[m] & (epic::NODE_STATE_RELEASED | epic::NODE_STATE_REMOVED)) &&
                    !(b->members.size() == 1 && m == b->cluster_node))
                    any = true;
            if (any && !buf.ids.push(b->id)) return AGES_ERR_OUT_OF_MEMORY;
        }
        if (buf.ids.empty()) break;
        for (uint64_t id : buf.ids) {
            Body* b = live_body(w, id);
            if (!b) continue;
            const ages_result r = break_body(w, b, buf, &released);
            if (r != AGES_OK) return r;
        }
    }
    return AGES_OK;
}

ages_result node_bits(const World& w, ages_destruct_object object, int32_t kind, uint32_t* out, uint32_t capacity,
                      uint32_t* out_count)
{
    const Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    uint8_t mask;
    if (kind == AGES_DESTRUCT_BITS_RELEASED) mask = epic::NODE_STATE_RELEASED;
    else if (kind == AGES_DESTRUCT_BITS_REMOVED) mask = epic::NODE_STATE_REMOVED;
    else if (kind == AGES_DESTRUCT_BITS_CRACKED) mask = kNodeCracked;
    else return AGES_ERR_INVALID_ARG;
    const uint32_t n = o->asset->view.node_count, words = (n + 31) / 32;
    *out_count = words;
    for (uint32_t i = 0; i < words && i < capacity; ++i) {
        uint32_t word = 0;
        for (uint32_t bit = 0; bit < 32 && i * 32 + bit < n; ++bit)
            if (o->node_flags[i * 32 + bit] & mask) word |= 1u << bit;
        out[i] = word;
    }
    return capacity < words ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

ages_result node_damage(const World& w, ages_destruct_object object, float* out, uint32_t capacity, uint32_t* out_count)
{
    const Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    const uint32_t n = o->asset->view.node_count;
    *out_count = n;
    for (uint32_t i = 0; i < n && i < capacity; ++i) {
        if (o->node_flags[i] & (epic::NODE_STATE_RELEASED | epic::NODE_STATE_REMOVED)) {
            out[i] = 1.0f;
            continue;
        }
        const float threshold = epic::node_threshold(o->asset->view, i, o->damage_scale);
        const float share = threshold > 0.0f ? o->wear[i] / threshold : 0.0f;
        out[i] = share < 1.0f ? share : 1.0f;
    }
    return capacity < n ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

namespace {
// The node a pose names its body by. Bodies split off by connectivity alone keep
// their parent's cluster node, so they go by their first member instead.
uint32_t pose_node(const Object& o, const Body& b, uint32_t slot)
{
    if (o.owner[b.cluster_node] == slot + 1 || b.members.empty()) return b.cluster_node;
    return b.members[0];
}
} // namespace

ages_result object_poses(const World& w, ages_destruct_object object, ages_destruct_pose* out, uint32_t capacity,
                         uint32_t* out_count)
{
    const Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    uint32_t count = 0;
    for (uint32_t slot = 0; slot < w.bodies.size(); ++slot) {
        const Body* b = w.bodies[slot];
        if (!b || b->object != o->id) continue;
        if (count < capacity) {
            ages_destruct_pose& p = out[count];
            p = ages_destruct_pose{};
            p.node = pose_node(*o, *b, slot);
            p.type = b->type;
            p.position = to_world(b->transform, rest_of(*o, p.node));
            p.flags = b->state_flags;
            p.rotation = b->transform.rot;
            p.linear_velocity = b->linear_velocity;
            p.angular_velocity = b->angular_velocity;
        }
        ++count;
    }
    *out_count = count;
    return capacity < count ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

namespace {
bool moved(const ages_vec3& a, const ages_vec3& b, float tolerance)
{
    return dmath::length(dmath::sub(a, b)) > tolerance;
}
} // namespace

ages_result set_poses(World& w, ages_destruct_object object, const ages_destruct_pose* poses, uint32_t count,
                      uint32_t* out_applied)
{
    Object* o = w.object(object.id);
    if (!o) return AGES_ERR_INVALID_HANDLE;
    const uint32_t n = o->asset->view.node_count;
    ages_result result = AGES_OK;
    uint32_t applied = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_destruct_pose& p = poses[i];
        const ages_quat& q = p.rotation;
        const float norm = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w; // AGES-AXIS-OK: quaternion norm
        if (p.node >= n || !finite3(p.position) || !finite3(p.linear_velocity) || !finite3(p.angular_velocity) ||
            !finite(norm) || !(norm > 1e-12f) ||
            (p.type != AGES_DESTRUCT_BODY_STATIC && p.type != AGES_DESTRUCT_BODY_KINEMATIC && p.type != AGES_DESTRUCT_BODY_DYNAMIC)) {
            result = AGES_ERR_INVALID_ARG;
            continue;
        }
        const uint32_t slot = o->owner[p.node];
        Body* b = slot ? w.bodies[slot - 1] : nullptr;
        // Only the body the pose names: one that still holds the node inside a
        // bigger piece (its break not replicated yet) stays where it is.
        if (!b || !b->object || pose_node(*o, *b, slot - 1) != p.node) continue;
        ++applied;
        if (p.type != b->type) {
            b->frozen = p.type == AGES_DESTRUCT_BODY_STATIC && b->type == AGES_DESTRUCT_BODY_DYNAMIC;
            b->type = p.type;
            b->asleep_time = 0.0f;
            if (!w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_TYPE))) return AGES_ERR_OUT_OF_MEMORY;
        }
        ages_transform t = b->transform;
        t.rot = dmath::quat_normalize(p.rotation);
        t.pos = dmath::sub(p.position, dmath::quat_rotate(t.rot, rest_of(*o, p.node)));
        t.scale = ages_vec3{1.0f, 1.0f, 1.0f};
        const ages_vec3 linear = b->type == AGES_DESTRUCT_BODY_STATIC ? ages_vec3{0.0f, 0.0f, 0.0f} : p.linear_velocity;
        const ages_vec3 angular = b->type == AGES_DESTRUCT_BODY_STATIC ? ages_vec3{0.0f, 0.0f, 0.0f} : p.angular_velocity;
        const ages_quat& r0 = b->transform.rot;
        const float dot = r0.x * t.rot.x + r0.y * t.rot.y + r0.z * t.rot.z + r0.w * t.rot.w; // AGES-AXIS-OK: quaternion dot
        const bool change = moved(t.pos, b->transform.pos, 1e-5f) || __builtin_fabsf(dot) < 1.0f - 1e-7f ||
                            moved(linear, b->linear_velocity, 1e-5f) || moved(angular, b->angular_velocity, 1e-5f);
        b->state_flags = p.flags & AGES_DESTRUCT_STATE_SLEEPING;
        if (!change) continue;
        b->transform = t;
        b->linear_velocity = linear;
        b->angular_velocity = angular;
        if (!w.ops.push(make_op(w, *o, *b, AGES_DESTRUCT_OP_BODY_SET_TRANSFORM))) return AGES_ERR_OUT_OF_MEMORY;
    }
    if (out_applied) *out_applied = applied;
    return result;
}

ages_result world_stats(const World& w, ages_destruct_world_stats* out)
{
    *out = ages_destruct_world_stats{};
    out->size = sizeof(*out);
    out->version = AGES_DESTRUCT_WORLD_STATS_VERSION;
    out->objects = w.object_ids.size();
    for (uint32_t k = 0; k < w.body_ids.size(); ++k) {
        const Body* b = live_body(w, w.body_ids.id_at(k));
        if (!b) continue;
        ++out->bodies;
        if (b->type == AGES_DESTRUCT_BODY_DYNAMIC) {
            ++out->dynamic_bodies;
            if (b->state_flags & AGES_DESTRUCT_STATE_SLEEPING) ++out->sleeping_bodies;
        }
        if (b->frozen) ++out->frozen_bodies;
    }
    out->culled_total = w.culled_total;
    return AGES_OK;
}

ages_result drain_ops(World& w, ages_destruct_op* out, uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining)
{
    const uint32_t n = w.ops.size() < capacity ? w.ops.size() : capacity;
    for (uint32_t i = 0; i < n; ++i) {
        out[i] = w.ops[i];
        if (out[i].kind == AGES_DESTRUCT_OP_BODY_DESTROY)
            if (Body* b = w.body(out[i].body.id)) free_body(w, b);
    }
    const uint32_t left = w.ops.size() - n;
    if (left && n) memmove(w.ops.data(), w.ops.data() + n, size_t(left) * sizeof(ages_destruct_op));
    w.ops.resize(left);
    *out_count = n;
    *out_remaining = left;
    return AGES_OK;
}

ages_result drain_events(World& w, ages_destruct_event* out, uint32_t capacity, uint32_t* out_count, uint32_t* out_remaining)
{
    const uint32_t n = w.events.size() < capacity ? w.events.size() : capacity;
    if (n) memcpy(out, w.events.data(), size_t(n) * sizeof(ages_destruct_event));
    const uint32_t left = w.events.size() - n;
    if (left && n) memmove(w.events.data(), w.events.data() + n, size_t(left) * sizeof(ages_destruct_event));
    w.events.resize(left);
    *out_count = n;
    *out_remaining = left;
    return AGES_OK;
}

namespace {

constexpr float kCrackGap = 0.004f; // of the parent's diameter

// The node itself or its nearest ancestor that is cracked and still a member of
// `b` (not its cluster); INDEX_NONE if none.
uint32_t cracked_ancestor(const Object& o, const Body& b, uint32_t node)
{
    const ages_destruct_node* nodes = o.asset->view.nodes;
    for (uint32_t x = node; x != b.cluster_node && nodes[x].parent != AGES_DESTRUCT_INDEX_NONE; x = nodes[x].parent)
        if (o.node_flags[x] & kNodeCracked) return x;
    return AGES_DESTRUCT_INDEX_NONE;
}

} // namespace

ages_result pieces_write(const World& w, const ages_destruct_pieces_batch& batch, uint32_t begin, uint32_t end)
{
    if (begin > end || end > batch.objects.count || end > batch.first_slot.count || !batch.objects.data ||
        !batch.first_slot.data || !batch.out.data)
        return AGES_ERR_INVALID_ARG;
    if (batch.objects.stride < sizeof(ages_destruct_object) || batch.first_slot.stride < sizeof(uint32_t) ||
        batch.out.stride < sizeof(ages_transform))
        return AGES_ERR_INVALID_ARG;
    ages_result result = AGES_OK;
    for (uint32_t i = begin; i < end; ++i) {
        ages_destruct_object handle;
        uint32_t first;
        memcpy(&handle, static_cast<const uint8_t*>(batch.objects.data) + size_t(i) * batch.objects.stride, sizeof(handle));
        memcpy(&first, static_cast<const uint8_t*>(batch.first_slot.data) + size_t(i) * batch.first_slot.stride, sizeof(first));
        const Object* o = w.object(handle.id);
        if (!o) {
            result = AGES_ERR_INVALID_HANDLE;
            continue;
        }
        const uint32_t n = o->asset->view.node_count;
        if (uint64_t(first) + n > batch.out.count) return AGES_ERR_BUFFER_TOO_SMALL;
        for (uint32_t k = 0; k < n; ++k) {
            ages_transform t{};
            t.rot = dmath::quat_identity();
            const uint32_t slot = o->owner[k];
            const Body* b = slot ? w.bodies[slot - 1] : nullptr;
            if (b) {
                float s = b->scale;
                if (b->cull_time >= 0.0f && b->cull_duration > 0.0f) {
                    const float c = b->cull_time / b->cull_duration;
                    if (c < s) s = c;
                }
                t = b->transform;
                // Shrink about the piece's centre.
                ages_vec3 offset = dmath::scale(rest_of(*o, k), 1.0f - s);
                // A cracked piece still held by its body sits a little apart from its
                // siblings, so the cuts show as cracks.
                const uint32_t crack = cracked_ancestor(*o, *b, k);
                if (crack != AGES_DESTRUCT_INDEX_NONE) {
                    const ages_destruct_node* nodes = o->asset->view.nodes;
                    const uint32_t parent = nodes[crack].parent;
                    const ages_vec3 away = dmath::sub(rest_of(*o, crack), rest_of(*o, parent));
                    const float length = dmath::length(away);
                    if (length > 0.0f) offset = dmath::add(offset, dmath::scale(away, kCrackGap * nodes[parent].diameter / length));
                }
                t.pos = to_world(b->transform, offset);
                t.scale = dmath::scale(o->scale, s);
            }
            memcpy(static_cast<uint8_t*>(batch.out.data) + size_t(first + k) * batch.out.stride, &t, sizeof(t));
        }
    }
    return result;
}

ages_result debug_edges(const World& w, ages_destruct_object object, ages_destruct_debug_edge* out, uint32_t capacity,
                        uint32_t* out_count)
{
    if (object.id && !w.object(object.id)) return AGES_ERR_INVALID_HANDLE;
    uint32_t total = 0;
    for (uint32_t i = 0; i < w.object_ids.size(); ++i) {
        const Object* o = w.object(w.object_ids.id_at(i));
        if (!o || (object.id && o->id != object.id)) continue;
        const epic::Asset& asset = o->asset->view;
        for (uint32_t e = 0; e < asset.edge_count; ++e, ++total) {
            if (total >= capacity) continue;
            const ages_destruct_edge& edge = asset.edges[e];
            ages_destruct_debug_edge d{};
            d.object.id = o->id;
            d.node_a = edge.node_a;
            d.node_b = edge.node_b;
            const float ta = epic::node_threshold(asset, edge.node_a, o->damage_scale);
            const float tb = epic::node_threshold(asset, edge.node_b, o->damage_scale);
            const float sa = ta > 0.0f ? o->damage[edge.node_a] / ta : 0.0f;
            const float sb = tb > 0.0f ? o->damage[edge.node_b] / tb : 0.0f;
            d.strain = sa > sb ? sa : sb;
            if (o->owner[edge.node_a] != o->owner[edge.node_b] || !o->owner[edge.node_a]) d.flags = AGES_DESTRUCT_DEBUG_EDGE_BROKEN;
            out[total] = d;
        }
    }
    *out_count = total;
    return capacity < total ? AGES_ERR_BUFFER_TOO_SMALL : AGES_OK;
}

} // namespace ages::destruct
