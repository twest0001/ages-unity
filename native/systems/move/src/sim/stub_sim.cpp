// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// A stand-in simulation to exercise the runtime before the ported one exists:
// intent drives velocity, one capsule sweep with one slide, a floor sweep, jump,
// teleport, set-mode. Its settings values are made up. Compiled out once
// epic/sim/sim_state.hpp exists.
#include "src/sim/full_state.hpp"

#ifdef AGES_MOVE_STUB_SIM

namespace ages {
namespace move {
namespace sim {

namespace {

ages_move_query make_sweep(const Vec3& start, const Vec3& end, const Quat& rot, const ages_move_capsule& c)
{
    ages_move_query q;
    memset(&q, 0, sizeof(q));
    q.kind = AGES_MOVE_QUERY_SWEEP_CAPSULE;
    q.start = start;
    q.end = end;
    q.rotation = rot;
    q.radius = c.radius;
    q.half_height = c.half_height;
    return q;
}

const ages_move_hit* first_block(const ages_move_query_result& r)
{
    for (uint32_t i = 0; i < r.hit_count; ++i)
        if ((r.hits[i].flags & AGES_MOVE_HIT_BLOCKING) && !(r.hits[i].flags & AGES_MOVE_HIT_START_PENETRATING))
            return &r.hits[i];
    return nullptr;
}

void set_mode(const SimTickArgs& a, FullState& s, EventSink& e, uint32_t mode)
{
    if (mode == s.sync.mode || a.set->find_mode(mode) < 0) return;
    e.emit(AGES_MOVE_EVENT_MODE_CHANGED, s.sync.mode, mode);
    s.sync.mode = mode;
}

}  // namespace

void tick(const SimTickArgs& a, FullState& s, QueryHook& queries, EventSink& events)
{
    const Space& space = *a.space;
    Vec3 position = s.sync.position;
    Vec3 velocity = s.sync.velocity;
    Quat orientation = s.sync.orientation;

    for (uint32_t i = 0; i < a.command_count; ++i) {
        const Command& c = a.commands[i];
        if (c.type == AGES_MOVE_CMD_INSTANT_EFFECT && c.kind == AGES_MOVE_EFFECT_TELEPORT) {
            const ages_move_teleport_params p = c.read<ages_move_teleport_params>();
            events.emit(AGES_MOVE_EVENT_TELEPORT_SUCCEEDED, 0, 0, position, p.target_location);
            position = p.target_location;
        } else if (c.type == AGES_MOVE_CMD_SET_MODE) {
            set_mode(a, s, events, c.mode);
        }
    }

    const float speed = a.set->common->max_speed;
    const Vec3 intent = space.horizontal(Vec3(a.input->move_input)).clamped_to_max_size(1.0f);
    Vec3 vertical = space.vertical(velocity);
    if (s.grounded) {
        vertical = Vec3();
        if ((a.flags & AGES_MOVE_CHAR_HANDLE_JUMP) && (a.input->flags & AGES_MOVE_INPUT_JUMP_JUST_PRESSED)) {
            vertical = space.up() * a.set->common->jump_upwards_speed;
            s.grounded = 0;
            events.emit(AGES_MOVE_EVENT_JUMPED);
        }
    } else {
        vertical += a.gravity * a.dt;
    }
    velocity = intent * speed + vertical;
    if (!intent.is_nearly_zero()) orientation = space.make_frame(intent, space.up());

    const Vec3 delta = velocity * a.dt;
    ages_move_query q = make_sweep(position, position + delta, orientation, s.capsule);
    const ages_move_query_result moved = queries.query(q);
    for (uint32_t i = 0; i < moved.hit_count; ++i)
        if (moved.hits[i].flags & AGES_MOVE_HIT_START_PENETRATING)
            position += Vec3(moved.hits[i].normal) * moved.hits[i].penetration_depth;
    if (const ages_move_hit* hit = first_block(moved)) {
        events.emit(AGES_MOVE_EVENT_IMPACT, 0, 0, delta, Vec3(), hit);
        const Vec3 normal = hit->normal;
        const Vec3 rest = delta * (1.0f - hit->time);
        position = Vec3(hit->location) + normal * a.units.cm(0.2f);
        const Vec3 slide = rest - normal * rest.dot(normal);
        q = make_sweep(position, position + slide, orientation, s.capsule);
        const ages_move_query_result slid = queries.query(q);
        const ages_move_hit* second = first_block(slid);
        position = second ? Vec3(second->location) + Vec3(second->normal) * a.units.cm(0.2f) : position + slide;
    } else {
        position += delta;
    }

    if (space.vertical(velocity).dot(space.up()) <= 0.0f) {
        const float reach = s.grounded ? a.set->common->max_step_height : a.units.cm(2.0f);
        q = make_sweep(position, position - space.up() * reach, orientation, s.capsule);
        const ages_move_query_result floor = queries.query(q);
        const ages_move_hit* hit = first_block(floor);
        const bool walkable = hit && Vec3(hit->impact_normal).dot(space.up()) >= a.set->common->max_walk_slope_cos;
        if (walkable) {
            position = Vec3(hit->location) + space.up() * a.units.cm(2.0f);
            velocity = space.horizontal(velocity);
        }
        if ((s.grounded != 0) != walkable) {
            s.grounded = walkable ? 1u : 0u;
            set_mode(a, s, events, walkable ? a.set->common->ground_mode : a.set->common->air_mode);
        }
    }

    s.sync.position = position;
    s.sync.velocity = velocity;
    s.sync.orientation = orientation;
    s.sync.move_direction_intent = intent;
    s.sync.flags = s.grounded ? AGES_MOVE_SYNC_ON_GROUND : AGES_MOVE_SYNC_IN_AIR;
}

void init_state(const SetView& set, const Space&, const ages_move_character_desc& d, FullState& out)
{
    memset(&out, 0, sizeof(out));
    out.sync.position = d.position;
    out.sync.orientation = d.orientation;
    out.sync.velocity = d.velocity;
    out.sync.mode = d.start_mode ? d.start_mode : set.default_mode;
    out.sync.flags = AGES_MOVE_SYNC_IN_AIR;
    out.capsule = d.capsule;
}

void to_sync_state(const FullState& state, ages_move_sync_state& out) { out = state.sync; }

void set_sync_state(const SetView&, FullState& state, const ages_move_sync_state& sync)
{
    state.sync = sync;
    state.grounded = (sync.flags & AGES_MOVE_SYNC_ON_GROUND) ? 1u : 0u;
}

ages_move_capsule capsule(const FullState& state) { return state.capsule; }

void set_capsule(FullState& state, const ages_move_capsule& c) { state.capsule = c; }

uint32_t active_tags(const SetView& set, const FullState& state, uint32_t* out, uint32_t capacity)
{
    const int32_t slot = set.find_mode(state.sync.mode);
    if (slot < 0) return 0;
    const ages_tag_set& tags = set.modes[slot].tags;
    for (uint32_t i = 0; i < tags.count && i < capacity; ++i) out[i] = tags.ids[i];
    return tags.count;
}

ages_result default_settings(int32_t kind, float meters_per_unit, void* out)
{
    Units units;
    units.meters_per_unit = meters_per_unit;
    uint32_t size = 0;
    memcpy(&size, out, sizeof(size));
    union {
        ages_move_common_settings common;
        ages_move_stance_settings stance;
        ages_move_walking_settings walking;
        ages_move_falling_settings falling;
        ages_move_flying_settings flying;
        ages_move_nav_walking_settings nav;
    } v;
    memset(&v, 0, sizeof(v));
    uint32_t full = 0;
    switch (kind) {
    case AGES_MOVE_SETTINGS_COMMON:
        full = sizeof(v.common);
        v.common.should_remain_vertical = 1;
        v.common.ground_mode = ages_name_id("walking");
        v.common.air_mode = ages_name_id("falling");
        v.common.swimming_mode = ages_name_id("swimming");
        v.common.max_walk_slope_cos = 0.7f;
        v.common.max_step_height = units.cm(40.0f);
        v.common.max_speed = units.cm(600.0f);
        v.common.jump_upwards_speed = units.cm(420.0f);
        break;
    case AGES_MOVE_SETTINGS_STANCE:
        full = sizeof(v.stance);
        v.stance.crouch_half_height = units.cm(60.0f);
        break;
    case AGES_MOVE_MODE_WALKING: full = sizeof(v.walking); break;
    case AGES_MOVE_MODE_FALLING: full = sizeof(v.falling); break;
    case AGES_MOVE_MODE_FLYING: full = sizeof(v.flying); break;
    case AGES_MOVE_MODE_NAV_WALKING: full = sizeof(v.nav); break;
    default: return AGES_ERR_UNSUPPORTED;
    }
    if (size < 8 || size > full) return AGES_ERR_INVALID_ARG;
    v.common.size = size;
    v.common.version = AGES_MOVE_DEFS_VERSION;
    memcpy(out, &v, size);
    return AGES_OK;
}

ages_result validate_settings(int32_t, const void* data, uint32_t size)
{
    return data && size >= 8 ? AGES_OK : AGES_ERR_INVALID_ARG;
}

bool validate_state(const SetView& set, const FullState& state)
{
    return set.find_mode(state.sync.mode) >= 0 && state.grounded <= 1u && Vec3(state.sync.position).is_finite()
        && Vec3(state.sync.velocity).is_finite() && Quat(state.sync.orientation).is_finite()
        && state.capsule.radius > 0.0f && state.capsule.half_height >= state.capsule.radius;
}

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
