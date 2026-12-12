// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Private/Perception/AISense_Sight.cpp, Classes/Perception/AISense_Sight.h, Classes/Perception/AISightTargetInterface.h, Private/AIHelpers.cpp (CheckIsTargetInSightCone)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// See sight.hpp.

#include "src/perception.hpp"

#include "ages/core/dmath.hpp"

namespace ages {
namespace envq {

namespace {

// AIHelpers CheckIsTargetInSightCone.
bool in_sight_cone(ages_vec3 start, ages_vec3 cone_dir, float angle_cos, float backward_offset, float near_sq, float far_sq,
                   ages_vec3 target, float tiny_sq)
{
    const ages_vec3 base = backward_offset == 0.0f ? start : dmath::sub(start, dmath::scale(cone_dir, backward_offset));
    const ages_vec3 to_target = dmath::sub(target, base);
    const float dist_sq = dmath::length_sq(to_target);
    if (!(dist_sq <= far_sq && dist_sq >= near_sq)) return false;
    if (dist_sq < tiny_sq) return true;
    return dmath::dot(dmath::scale(to_target, 1.0f / dmath::sqrt(dist_sq)), cone_dir) >= angle_cos;
}

struct Digest {  // FDigestedSightProperties
    float sight_sq, lose_sq, cos, backward, near_sq, auto_sq;
    uint32_t affiliation;
};

Digest digest_of(const Listener& l)
{
    const ages_envq_sense_config& c = l.config.senses[AGES_ENVQ_SENSE_SIGHT];
    Digest d;
    d.sight_sq = (c.range + c.backward_offset) * (c.range + c.backward_offset);
    d.lose_sq = (c.lose_range + c.backward_offset) * (c.lose_range + c.backward_offset);
    d.backward = c.backward_offset;
    d.near_sq = c.near_clip_radius * c.near_clip_radius;
    d.cos = dmath::cos(c.peripheral_half_angle);
    d.affiliation = c.affiliation;
    d.auto_sq = c.auto_success_range >= 0.0f ? c.auto_success_range * c.auto_success_range : -1.0f;
    return d;
}

// UAISense_Sight::CalcQueryImportance.
float query_importance(const Perception& p, const Listener& l, ages_vec3 target, float radius_sq)
{
    const ages_envq_world_desc& desc = world_desc(*p.world);
    const float dist_sq = dmath::distance_sq(l.eye, target);
    const float top = desc.max_query_importance;
    if (dist_sq <= desc.high_importance_distance * desc.high_importance_distance) return top;
    if (!(radius_sq > 0.0f)) return 0.0f;
    const float v = (desc.sight_limit_query_importance - top) / radius_sq * dist_sq + top;
    return v < 0.0f ? 0.0f : v > top ? top : v;
}

// Score descending (FSortPredicate), then (listener, target).
bool before(const SightQuery& a, const SightQuery& b)
{
    if (a.score != b.score) return a.score > b.score;
    if (a.listener != b.listener) return a.listener < b.listener;
    return a.target < b.target;
}

void sift_down(SightQuery* q, uint32_t root, uint32_t count)
{
    for (;;) {
        uint32_t child = root * 2 + 1;
        if (child >= count) return;
        if (child + 1 < count && before(q[child], q[child + 1])) ++child;
        if (!before(q[root], q[child])) return;
        const SightQuery t = q[root];
        q[root] = q[child];
        q[child] = t;
        root = child;
    }
}

// Heap sort: in place, no allocation; the order is total.
void sort_queries(SightQuery* q, uint32_t count)
{
    for (uint32_t i = count / 2; i-- > 0;) sift_down(q, i, count);
    for (uint32_t end = count; end > 1; --end) {
        const SightQuery t = q[0];
        q[0] = q[end - 1];
        q[end - 1] = t;
        sift_down(q, 0, end - 1);
    }
}

float score_of(const SightSense& s, const SightQuery& q) { return float(s.updates - q.processed) + q.importance; }

// UpdateQueryVisibilityStatus: update the query, stage the stimulus if any.
void update_visibility(SightSense& s, SightQuery& q, const Listener& l, bool visible, ages_vec3 seen, bool has_seen,
                       float strength, ages_vec3 target_pos, uint32_t visit, Array<SightStimulus>& out)
{
    SightStimulus staged;
    staged.listener = q.listener;
    staged.target = q.target;
    staged.visit = visit;
    if (visible) {
        staged.stimulus = make_stimulus(AGES_ENVQ_SENSE_SIGHT, strength, has_seen ? seen : q.last_seen, l.eye);
        out.push(staged);
        q.last_result = 1;
        if (has_seen) q.last_seen = seen;
    } else if (q.last_result) {
        staged.stimulus = make_stimulus(AGES_ENVQ_SENSE_SIGHT, 0.0f, target_pos, l.eye, false);
        out.push(staged);
        q.last_result = 0;
        q.last_seen = invalid_location();
    }
    q.processed = s.updates;
}

bool body_or_unsensed(const Perception& p, const Listener& l, const Entity& target, uint32_t affiliation)
{
    return target.id == l.body || !should_sense_team(world_attitude(*p.world, l.team, target.team), affiliation);
}

// RegisterNewQuery.
bool add_query(Perception& p, const Listener& l, const Entity& target, uint32_t last_result)
{
    SightSense& s = p.sight;
    const Digest d = digest_of(l);
    if (body_or_unsensed(p, l, target, d.affiliation)) return false;
    SightQuery q;
    q.listener = l.handle;
    q.target = target.id;
    q.processed = s.updates;
    q.importance = query_importance(p, l, target.pos, d.sight_sq);
    q.last_result = last_result;
    if (q.importance > 0.0f) return s.in_range.push(q);
    s.out_of_range_dirty = 1;
    return s.out_of_range.push(q);
}

// Remove every query of the pair (0 = any), noting if one was visible.
bool remove_queries(SightSense& s, uint64_t listener, uint64_t target)
{
    bool seen = false;
    const auto match = [&](const SightQuery& q) {
        return (listener == 0 || q.listener == listener) && (target == 0 || q.target == target);
    };
    uint32_t n = 0;
    for (const SightQuery& q : s.in_range) {
        if (match(q)) seen = seen || q.last_result;
        else s.in_range[n++] = q;
    }
    s.in_range.resize(n);
    n = 0;
    for (const SightQuery& q : s.out_of_range) {
        if (match(q)) {
            seen = seen || q.last_result;
            s.out_of_range_dirty = 1;
        } else {
            s.out_of_range[n++] = q;
        }
    }
    s.out_of_range.resize(n);
    for (PendingSight& pq : s.pending) {
        if (!pq.dead && match(pq.query)) {
            seen = seen || pq.query.last_result;
            pq.dead = 1;
        }
    }
    return seen;
}

SightQuery* find_query(SightSense& s, uint64_t listener, uint64_t target)
{
    for (SightQuery& q : s.in_range)
        if (q.listener == listener && q.target == target) return &q;
    for (SightQuery& q : s.out_of_range)
        if (q.listener == listener && q.target == target) return &q;
    for (PendingSight& pq : s.pending)
        if (!pq.dead && pq.query.listener == listener && pq.query.target == target) return &pq.query;
    return nullptr;
}

uint32_t find_target(const SightSense& s, uint64_t id, uint32_t* out_insert)
{
    uint32_t lo = 0, hi = s.targets.size();
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (s.targets[mid] < id) lo = mid + 1;
        else hi = mid;
    }
    if (out_insert) *out_insert = lo;
    return lo < s.targets.size() && s.targets[lo] == id ? lo : UINT32_MAX;
}

}  // namespace

// Idempotent (5.9 can add duplicate queries for a source registered twice): a
// known target keeps its queries; only affiliation changes add or remove them.
void sight_register_target(Perception& p, uint64_t entity)
{
    SightSense& s = p.sight;
    const Entity* e = world_entity_find(*p.world, entity);
    if (!e) return;
    uint32_t insert_at = 0;
    const bool known = find_target(s, entity, &insert_at) != UINT32_MAX;
    if (!known && !s.targets.insert(insert_at, entity)) return;
    for (uint32_t i = 0; i < p.listeners.size(); ++i) {
        const Listener& l = *p.listeners[i];
        if (!l.has_sense(AGES_ENVQ_SENSE_SIGHT)) continue;
        const bool exists = known && find_query(s, l.handle, entity) != nullptr;
        const bool wanted = !body_or_unsensed(p, l, *e, l.config.senses[AGES_ENVQ_SENSE_SIGHT].affiliation);
        if (wanted && !exists) add_query(p, l, *e, 0);
        else if (!wanted && exists) remove_queries(s, l.handle, entity);
    }
}

void sight_remove_target(Perception& p, uint64_t entity)
{
    SightSense& s = p.sight;
    const uint32_t i = find_target(s, entity, nullptr);
    if (i == UINT32_MAX) return;
    s.targets.remove_at(i);
    remove_queries(s, 0, entity);
}

void sight_rebuild_listener(Perception& p, const Listener& l)
{
    SightSense& s = p.sight;
    // The targets it currently sees, ascending, from one pass over the lists.
    Array<uint64_t> visible(world_host(*p.world), AGES_MEM_TEMP);
    const auto note = [&](const SightQuery& q) {
        if (q.listener != l.handle || !q.last_result) return;
        uint32_t at = visible.size();
        while (at > 0 && visible[at - 1] > q.target) --at;
        visible.insert(at, q.target);
    };
    for (const SightQuery& q : s.in_range) note(q);
    for (const SightQuery& q : s.out_of_range) note(q);
    for (const PendingSight& pq : s.pending)
        if (!pq.dead) note(pq.query);
    remove_queries(s, l.handle, 0);
    if (!l.has_sense(AGES_ENVQ_SENSE_SIGHT)) return;
    uint32_t v = 0;  // both ascending
    for (uint64_t target : s.targets) {
        while (v < visible.size() && visible[v] < target) ++v;
        const Entity* e = world_entity_find(*p.world, target);
        if (e) add_query(p, l, *e, v < visible.size() && visible[v] == target ? 1u : 0u);
    }
}

void sight_remove_listener(Perception& p, uint64_t listener) { remove_queries(p.sight, listener, 0); }

// ForgetPreviousResult.
void sight_forget(Perception& p, uint64_t listener, uint64_t target)
{
    SightQuery* q = find_query(p.sight, listener, target);
    if (!q) return;
    q->last_seen = invalid_location();
    q->last_result = 0;
}

// UAISense_Sight::Update.
uint32_t sight_begin(Perception& p, ages_envq_los_request* out_requests, uint32_t max_requests)
{
    SightSense& s = p.sight;
    World& world = *p.world;
    ++s.updates;
    s.pending.clear();
    s.staged.clear();

    if (s.out_of_range_dirty) {
        for (SightQuery& q : s.out_of_range) q.score = score_of(s, q);
        sort_queries(s.out_of_range.data(), s.out_of_range.size());
        s.next_out_of_range = 0;
        s.out_of_range_dirty = 0;
    }
    for (SightQuery& q : s.in_range) q.score = score_of(s, q);
    sort_queries(s.in_range.data(), s.in_range.size());

    const uint32_t in_count = s.in_range.size();
    const uint32_t out_count = s.out_of_range.size();
    // What to do with each visited query: 0 keep, 1 swap lists, 2 left (pending or invalid).
    Array<uint8_t> in_op(world_host(world), AGES_MEM_TEMP), out_op(world_host(world), AGES_MEM_TEMP);
    const uint32_t reserve = max_requests < in_count + out_count ? max_requests : in_count + out_count;
    if (!in_op.resize(in_count) || !out_op.resize(out_count) || !s.pending.reserve(reserve)) return 0;

    uint32_t in_itr = 0, out_itr = 0, requests = 0, visit = 0;
    const float tiny_sq = world.space.units.cm(1.0e-4f) * world.space.units.cm(1.0e-4f);
    while (in_itr < in_count || out_itr < out_count) {
        if (requests >= max_requests) break;
        SightQuery* in_q = in_itr < in_count ? &s.in_range[in_itr] : nullptr;
        const uint32_t out_index = out_itr < out_count ? (s.next_out_of_range + out_itr) % out_count : 0;
        SightQuery* out_q = out_itr < out_count ? &s.out_of_range[out_index] : nullptr;
        if (out_q) out_q->score = score_of(s, *out_q);

        const bool is_in = (in_q && out_q) ? in_q->score > out_q->score : out_q == nullptr;
        SightQuery& q = is_in ? *in_q : *out_q;
        uint8_t& op = is_in ? in_op[in_itr] : out_op[out_index];
        if (is_in) ++in_itr;
        else ++out_itr;
        ++visit;

        const Listener* l = p.find_listener(q.listener);
        const Entity* target = world_entity_find(world, q.target);
        if (!l || !target) {
            op = 2;  // removed
            continue;
        }

        const Digest d = digest_of(*l);
        const bool was_visible = q.last_result != 0;
        bool visible = false, decided = true, has_seen = false;
        // ShouldAutomaticallySeeTarget: no range or cone check.
        if (d.auto_sq >= 0.0f && q.last_seen.x != FLT_MAX && dmath::distance_sq(target->pos, q.last_seen) <= d.auto_sq) {  // AGES-AXIS-OK: invalid-location sentinel
            visible = true;
        } else if (in_sight_cone(l->eye, l->dir, d.cos, d.backward, d.near_sq, was_visible ? d.lose_sq : d.sight_sq,
                                 target->pos, tiny_sq)) {
            decided = false;
        }

        if (!decided) {
            ages_envq_los_request r = {};
            r.from = l->eye;
            r.to = dmath::add(target->pos, target->sight_offset);
            r.flags = (was_visible ? AGES_ENVQ_LOS_WAS_VISIBLE : 0u)
                | ((target->flags & AGES_ENVQ_ENTITY_HOST_VISIBILITY) ? AGES_ENVQ_LOS_HOST_VISIBILITY : 0u);
            r.channel = world_desc(world).sight_channel;
            r.ignore_entity = l->body;
            r.target_entity = target->id;
            r.listener.id = l->handle;
            PendingSight pq;
            pq.query = q;
            pq.target_pos = target->pos;
            pq.visit = visit;
            pq.in_range = is_in ? 1u : 0u;
            if (!s.pending.push(pq)) break;
            out_requests[requests++] = r;
            op = 2;
            continue;
        }

        update_visibility(s, q, *l, visible, invalid_location(), has_seen, 1.0f, target->pos, visit, s.staged);
        q.importance = query_importance(p, *l, target->pos, was_visible ? d.lose_sq : d.sight_sq);
        if (is_in != (q.importance > 0.0f)) op = 1;
    }

    // Apply the list moves (QueryOperations).
    Array<SightQuery> to_out(world_host(world), AGES_MEM_TEMP), to_in(world_host(world), AGES_MEM_TEMP);
    if (out_count) s.next_out_of_range = (s.next_out_of_range + out_itr) % out_count;
    uint32_t n = 0;
    for (uint32_t i = 0; i < in_count; ++i) {
        if (in_op[i] == 1) to_out.push(s.in_range[i]);
        else if (in_op[i] == 0) s.in_range[n++] = s.in_range[i];
    }
    s.in_range.resize(n);
    n = 0;
    const uint32_t cursor = s.next_out_of_range;
    for (uint32_t i = 0; i < out_count; ++i) {
        if (out_op[i] == 0) {
            s.out_of_range[n++] = s.out_of_range[i];
            continue;
        }
        if (out_op[i] == 1) to_in.push(s.out_of_range[i]);
        if (i < cursor) --s.next_out_of_range;
    }
    s.out_of_range.resize(n);
    // Keep the out of range order: insert at the round-robin cursor, behind it.
    for (const SightQuery& q : to_out)
        if (s.out_of_range.insert(s.next_out_of_range, q)) ++s.next_out_of_range;
    for (const SightQuery& q : to_in) s.in_range.push(q);
    if (s.out_of_range.empty()) s.next_out_of_range = 0;
    else s.next_out_of_range %= s.out_of_range.size();
    return requests;
}

// OnPendingQueryProcessed for each request, then register in visit order.
void sight_end(Perception& p, const ages_envq_los_result* results)
{
    SightSense& s = p.sight;
    World& world = *p.world;
    Array<SightStimulus> answered(world_host(world), AGES_MEM_TEMP);

    if (!results) {
        // Dropped: keep score and age, so they are first next update.
        for (const PendingSight& pq : s.pending)
            if (!pq.dead && pq.in_range) s.in_range.push(pq.query);
        for (uint32_t i = s.pending.size(); i-- > 0;) {
            const PendingSight& pq = s.pending[i];
            if (pq.dead || pq.in_range) continue;
            const uint32_t at = s.next_out_of_range <= s.out_of_range.size() ? s.next_out_of_range : s.out_of_range.size();
            s.out_of_range.insert(at, pq.query);
        }
    } else {
        for (uint32_t i = 0; i < s.pending.size(); ++i) {
            PendingSight& pq = s.pending[i];
            if (pq.dead) continue;
            SightQuery q = pq.query;
            const Listener* l = p.find_listener(q.listener);
            const Entity* target = world_entity_find(world, q.target);
            if (!l || !target) continue;
            const ages_envq_los_result& r = results[i];
            bool visible;
            ages_vec3 seen = pq.target_pos;
            float strength = 1.0f;
            if (target->flags & AGES_ENVQ_ENTITY_HOST_VISIBILITY) {
                visible = r.visible != 0;
                seen = r.seen_location;
                if (r.strength > 0.0f) strength = r.strength;
            } else {
                visible = !r.hit || r.hit_entity == q.target;
            }
            const Digest d = digest_of(*l);
            const bool was_visible = q.last_result != 0;
            update_visibility(s, q, *l, visible, seen, true, strength, target->pos, pq.visit, answered);
            q.importance = query_importance(p, *l, target->pos, was_visible ? d.lose_sq : d.sight_sq);
            if (q.importance > 0.0f) {
                s.in_range.push(q);
            } else if (s.out_of_range_dirty) {
                s.out_of_range.push(q);
            } else {
                const uint32_t at = s.next_out_of_range <= s.out_of_range.size() ? s.next_out_of_range : s.out_of_range.size();
                if (s.out_of_range.insert(at, q)) ++s.next_out_of_range;
            }
        }
    }
    s.pending.clear();

    // Merge the two visit-ordered lists: 5.9's synchronous event order.
    uint32_t a = 0, b = 0;
    while (a < s.staged.size() || b < answered.size()) {
        const bool take_a = b >= answered.size() || (a < s.staged.size() && s.staged[a].visit < answered[b].visit);
        const SightStimulus& st = take_a ? s.staged[a++] : answered[b++];
        Listener* l = p.find_listener(st.listener);
        if (l) register_stimulus(l->memory, st.target, st.stimulus);
    }
    s.staged.clear();
}

}  // namespace envq
}  // namespace ages
