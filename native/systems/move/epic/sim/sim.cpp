// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/DefaultMovementSet/Settings/{CommonLegacyMovementSettings,StanceSettings}.h,
//   Public/DefaultMovementSet/Modes/{WalkingMode,FallingMode,FlyingMode,NavWalkingMode}.h (defaults),
//   Public/MoverDataModelTypes.h (sync state), Private/MoverTypes.cpp (tags)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Character state creation and conversion, tags, settings defaults and checks.
#include "ages/ages_tags.h"
#include "epic/sim/internal.hpp"

namespace ages {
namespace move {
namespace sim {

static int32_t mode_kind(const SetView& set, uint32_t mode)
{
    const int32_t slot = set.find_mode(mode);
    return slot >= 0 ? set.modes[slot].kind : 0;
}

static uint32_t sync_flags(const SetView& set, const FullState& state)
{
    uint32_t flags = 0;
    const int32_t kind = mode_kind(set, state.sync.mode);
    if (kind == AGES_MOVE_MODE_WALKING || kind == AGES_MOVE_MODE_NAV_WALKING)
        flags |= AGES_MOVE_SYNC_ON_GROUND;
    else if (kind != 0)
        flags |= AGES_MOVE_SYNC_IN_AIR;
    for (uint32_t i = 0; i < state.modifier_count; ++i)
        if (state.modifiers[i].stance == AGES_MOVE_STANCE_CROUCH) flags |= AGES_MOVE_SYNC_CROUCHED;
    return flags;
}

void init_state(const SetView& set, const Space& space, const ages_move_character_desc& desc, FullState& out)
{
    (void)space;
    memset(static_cast<void*>(&out), 0, sizeof(out));
    out.sync.position = desc.position;
    out.sync.mode = desc.start_mode;
    out.sync.orientation = desc.orientation;
    out.sync.velocity = desc.velocity;
    out.sync.base_rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    out.sync.flags = sync_flags(set, out);
    out.capsule = desc.capsule;
    clear_floor(out.blackboard.floor);
    clear_floor(out.blackboard.nav_floor);
    out.blackboard.base.rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
}

void to_sync_state(const FullState& state, ages_move_sync_state& out) { out = state.sync; }

void set_sync_state(const SetView& set, FullState& state, const ages_move_sync_state& sync)
{
    const ages_move_capsule shape = state.capsule;
    const uint32_t next_sim_id = state.next_sim_id;
    memset(static_cast<void*>(&state), 0, sizeof(state));
    state.sync = sync;
    state.sync._pad0 = 0;
    state.sync._pad1 = 0;
    state.capsule = shape;
    state.next_sim_id = next_sim_id;
    state.sync.flags = sync_flags(set, state);
    clear_floor(state.blackboard.floor);
    clear_floor(state.blackboard.nav_floor);
    state.blackboard.base.rotation = ages_quat{0.0f, 0.0f, 0.0f, 1.0f};
    if (sync.base_body != 0u) {
        // Keep riding the base: the contact is where the character is now.
        BaseInfo& base = state.blackboard.base;
        base.body = sync.base_body;
        base.bone = sync.base_bone;
        base.rotation = sync.base_rotation;
        base.position = sync.base_position;
        base.contact_local = Quat(sync.base_rotation).unrotate(Vec3(sync.position) - Vec3(sync.base_position));
    }
}

ages_move_capsule capsule(const FullState& state) { return state.capsule; }

void set_capsule(FullState& state, const ages_move_capsule& value) { state.capsule = value; }

uint32_t active_tags(const SetView& set, const FullState& state, uint32_t* out, uint32_t capacity)
{
    uint32_t count = 0;
    const auto add = [&](uint32_t tag) {
        if (tag == 0u) return;
        for (uint32_t i = 0; i < count && i < capacity; ++i)
            if (out[i] == tag) return;
        if (count < capacity) out[count] = tag;
        ++count;
    };
    const int32_t slot = set.find_mode(state.sync.mode);
    if (slot >= 0) {
        const ModeView& mode = set.modes[slot];
        switch (mode.kind) {
        case AGES_MOVE_MODE_WALKING:
            add(ages_tag_id("Move.IsOnGround"));
            break;
        case AGES_MOVE_MODE_NAV_WALKING:
            add(ages_tag_id("Move.IsOnGround"));
            add(ages_tag_id("Move.IsNavWalking"));
            break;
        case AGES_MOVE_MODE_FALLING:
            add(ages_tag_id("Move.IsInAir"));
            add(ages_tag_id("Move.IsFalling"));
            add(ages_tag_id("Move.SkipVerticalAnimRootMotion"));
            break;
        case AGES_MOVE_MODE_FLYING:
            add(ages_tag_id("Move.IsInAir"));
            add(ages_tag_id("Move.IsFlying"));
            break;
        default:
            break;
        }
        for (uint32_t i = 0; i < mode.tags.count && i < sizeof(mode.tags.ids) / sizeof(mode.tags.ids[0]); ++i)
            add(mode.tags.ids[i]);
    }
    for (uint32_t i = 0; i < state.move_count; ++i) add(state.moves[i].tag);
    for (uint32_t i = 0; i < state.modifier_count; ++i) {
        if (state.modifiers[i].stance == AGES_MOVE_STANCE_CROUCH) add(ages_tag_id("Move.IsCrouching"));
        add(state.modifiers[i].tag);
    }
    return count;
}

// ---- settings --------------------------------------------------------------------

namespace {

union AnySettings {
    ages_move_common_settings common;
    ages_move_stance_settings stance;
    ages_move_walking_settings walking;
    ages_move_falling_settings falling;
    ages_move_flying_settings flying;
    ages_move_nav_walking_settings nav;
};

uint32_t settings_size(int32_t kind)
{
    switch (kind) {
    case AGES_MOVE_SETTINGS_COMMON: return sizeof(ages_move_common_settings);
    case AGES_MOVE_SETTINGS_STANCE: return sizeof(ages_move_stance_settings);
    case AGES_MOVE_MODE_WALKING: return sizeof(ages_move_walking_settings);
    case AGES_MOVE_MODE_FALLING: return sizeof(ages_move_falling_settings);
    case AGES_MOVE_MODE_FLYING: return sizeof(ages_move_flying_settings);
    case AGES_MOVE_MODE_NAV_WALKING: return sizeof(ages_move_nav_walking_settings);
    default: return 0;
    }
}

bool at_least_zero(float v) { return is_finite(v) && v >= 0.0f; }

}  // namespace

ages_result default_settings(int32_t kind, float meters_per_unit, void* out)
{
    const uint32_t full = settings_size(kind);
    if (full == 0u) return AGES_ERR_UNSUPPORTED;
    uint32_t size = 0;
    memcpy(&size, out, sizeof(size));
    if (size < 8u || size > full) return AGES_ERR_INVALID_ARG;
    Units units;
    units.meters_per_unit = meters_per_unit;
    const auto cm = [&](float v) { return units.cm(v); };

    AnySettings v;
    memset(&v, 0, sizeof(v));
    switch (kind) {
    case AGES_MOVE_SETTINGS_COMMON: {
        ages_move_common_settings& c = v.common;
        c.should_remain_vertical = 1;
        c.ground_mode = ages_name_id("walking");
        c.air_mode = ages_name_id("falling");
        c.swimming_mode = ages_name_id("swimming");
        c.max_walk_slope_cos = 0.71f;
        c.floor_sweep_distance = cm(40.0f);
        c.use_flat_base_for_floor_checks = 1;
        c.perch_radius_threshold = 0.0f;
        c.max_step_height = cm(40.0f);
        c.max_speed = cm(800.0f);
        c.use_acceleration_for_velocity_move = 1;
        c.ground_friction = 8.0f;
        c.braking_friction = 8.0f;
        c.braking_friction_factor = 2.0f;
        c.use_separate_braking_friction = 0;
        c.deceleration = cm(4000.0f);
        c.acceleration = cm(4000.0f);
        c.turning_rate = Units::deg(500.0f);
        c.turning_boost = 8.0f;
        c.ignore_base_rotation = 0;
        c.jump_upwards_speed = cm(500.0f);
        c.swimming_start_immersion_depth = cm(64.5f);
        c.swimming_ideal_immersion_depth = cm(51.66f);
        c.swimming_stop_immersion_depth = cm(39.9f);
        c.analog_speed_proportional = 1;
        break;
    }
    case AGES_MOVE_SETTINGS_STANCE:
        v.stance.crouching_max_acceleration = cm(2000.0f);
        v.stance.crouching_max_speed = cm(200.0f);
        v.stance.crouch_half_height = cm(55.0f);
        v.stance.crouched_eye_height = cm(50.0f);
        break;
    case AGES_MOVE_MODE_WALKING:
        v.walking.floor_check_policy = AGES_MOVE_FLOOR_CHECK_ON_DYNAMIC_BASE;
        break;
    case AGES_MOVE_MODE_FALLING:
        v.falling.cancel_vertical_speed_on_landing = 1;
        v.falling.air_control_percentage = 0.4f;
        v.falling.falling_deceleration = cm(200.0f);
        v.falling.falling_lateral_friction = 0.0f;
        v.falling.over_terminal_speed_falling_deceleration = cm(800.0f);
        v.falling.terminal_movement_plane_speed = cm(1500.0f);
        v.falling.should_clamp_terminal_vertical_speed = 1;
        v.falling.vertical_falling_deceleration = cm(4000.0f);
        v.falling.terminal_vertical_speed = cm(2000.0f);
        break;
    case AGES_MOVE_MODE_NAV_WALKING:
        v.nav.sweep_while_nav_walking = 1;
        v.nav.project_nav_mesh_walking = 0;
        v.nav.projection_height_scale_up = 0.67f;
        v.nav.projection_height_scale_down = 1.0f;
        v.nav.projection_interval = 0.1f;
        v.nav.projection_interp_speed = 12.0f;
        v.nav.project_to_geometry = AGES_MOVE_NAV_PROJECT_TOP;
        v.nav.off_nav_mesh = AGES_MOVE_OFF_NAV_SWITCH_TO_WALKING;
        v.nav.slide_along_nav_mesh_edge = 0;
        break;
    default:
        break;
    }
    v.common.size = size;  // every struct starts with size and version
    v.common.version = AGES_MOVE_DEFS_VERSION;
    memcpy(out, &v, size);
    return AGES_OK;
}

ages_result validate_settings(int32_t kind, const void* data, uint32_t size)
{
    const uint32_t full = settings_size(kind);
    if (full == 0u) return AGES_ERR_UNSUPPORTED;
    if (!data || size != full) return AGES_ERR_INVALID_ARG;
    AnySettings v;
    memset(&v, 0, sizeof(v));
    memcpy(&v, data, size);
    if (v.common.size != full || v.common.version != AGES_MOVE_DEFS_VERSION) return AGES_ERR_INVALID_ARG;
    bool ok = true;
    switch (kind) {
    case AGES_MOVE_SETTINGS_COMMON: {
        const ages_move_common_settings& c = v.common;
        ok = c.should_remain_vertical <= 1u && c.use_flat_base_for_floor_checks <= 1u &&
             c.use_acceleration_for_velocity_move <= 1u && c.use_separate_braking_friction <= 1u &&
             c.ignore_base_rotation <= 1u && c.analog_speed_proportional <= 1u && is_finite(c.max_walk_slope_cos) && abs(c.max_walk_slope_cos) <= 1.0f &&
             is_finite(c.turning_rate) && at_least_zero(c.floor_sweep_distance) && at_least_zero(c.perch_radius_threshold) &&
             at_least_zero(c.max_step_height) && at_least_zero(c.max_speed) && at_least_zero(c.ground_friction) &&
             at_least_zero(c.braking_friction) && at_least_zero(c.braking_friction_factor) && at_least_zero(c.deceleration) &&
             at_least_zero(c.acceleration) && at_least_zero(c.turning_boost) && is_finite(c.jump_upwards_speed) &&
             is_finite(c.swimming_start_immersion_depth) && is_finite(c.swimming_ideal_immersion_depth) &&
             is_finite(c.swimming_stop_immersion_depth);
        break;
    }
    case AGES_MOVE_SETTINGS_STANCE:
        ok = at_least_zero(v.stance.crouching_max_acceleration) && at_least_zero(v.stance.crouching_max_speed) &&
             at_least_zero(v.stance.crouch_half_height) && is_finite(v.stance.crouched_eye_height);
        break;
    case AGES_MOVE_MODE_WALKING:
        ok = v.walking.floor_check_policy >= AGES_MOVE_FLOOR_CHECK_ALWAYS &&
             v.walking.floor_check_policy <= AGES_MOVE_FLOOR_CHECK_ON_DYNAMIC_BASE;
        break;
    case AGES_MOVE_MODE_FALLING: {
        const ages_move_falling_settings& f = v.falling;
        ok = f.cancel_vertical_speed_on_landing <= 1u && f.should_clamp_terminal_vertical_speed <= 1u &&
             at_least_zero(f.air_control_percentage) && at_least_zero(f.falling_deceleration) &&
             at_least_zero(f.falling_lateral_friction) && at_least_zero(f.over_terminal_speed_falling_deceleration) &&
             at_least_zero(f.terminal_movement_plane_speed) && at_least_zero(f.vertical_falling_deceleration) &&
             at_least_zero(f.terminal_vertical_speed);
        break;
    }
    case AGES_MOVE_MODE_FLYING:
        ok = v.flying.respect_distance_over_walkable_surfaces <= 1u;
        break;
    case AGES_MOVE_MODE_NAV_WALKING: {
        const ages_move_nav_walking_settings& n = v.nav;
        ok = n.sweep_while_nav_walking <= 1u && n.project_nav_mesh_walking <= 1u && n.slide_along_nav_mesh_edge <= 1u &&
             at_least_zero(n.projection_height_scale_up) && at_least_zero(n.projection_height_scale_down) &&
             at_least_zero(n.projection_interval) && at_least_zero(n.projection_interp_speed) &&
             n.project_to_geometry >= AGES_MOVE_NAV_PROJECT_CLOSEST && n.project_to_geometry <= AGES_MOVE_NAV_PROJECT_TOP &&
             n.off_nav_mesh >= AGES_MOVE_OFF_NAV_SWITCH_TO_WALKING && n.off_nav_mesh <= AGES_MOVE_OFF_NAV_ROTATE_ONLY;
        break;
    }
    default:
        break;
    }
    return ok ? AGES_OK : AGES_ERR_INVALID_ARG;
}

// ---- untrusted states ---------------------------------------------------------------

static bool valid_floor(const FloorResult& f)
{
    return f.blocking <= 1u && f.walkable <= 1u && f.line_trace <= 1u && is_finite(f.floor_dist) && is_finite(f.line_dist) &&
           is_finite(f.hit.time) && is_finite(f.hit.penetration_depth) && is_finite(f.hit.walkable_slope_cos) &&
           f.hit.location.is_finite() && f.hit.normal.is_finite() && f.hit.impact_point.is_finite() &&
           f.hit.impact_normal.is_finite() && f.hit.trace_start.is_finite() && f.hit.trace_end.is_finite();
}

bool validate_state(const SetView& set, const FullState& state)
{
    const ages_move_sync_state& s = state.sync;
    if (set.find_mode(s.mode) < 0 || !Vec3(s.position).is_finite() || !Vec3(s.velocity).is_finite() ||
        !Quat(s.orientation).is_finite() || !Vec3(s.angular_velocity).is_finite() ||
        !Vec3(s.move_direction_intent).is_finite() || !Quat(s.base_rotation).is_finite() ||
        !Vec3(s.base_position).is_finite())
        return false;
    if (!(state.capsule.radius > 0.0f) || !(state.capsule.half_height >= state.capsule.radius) ||
        !is_finite(state.capsule.half_height))
        return false;
    if (state.move_count > AGES_MOVE_MAX_LAYERED_MOVES || state.modifier_count > AGES_MOVE_MAX_MODIFIERS) return false;
    for (uint32_t i = 0; i < state.move_count; ++i)
        if (!validate_move_slot(set, state.moves[i])) return false;
    for (uint32_t i = 0; i < state.modifier_count; ++i)
        if (state.modifiers[i].kind != AGES_MOVE_MODIFIER_STANCE || state.modifiers[i].stance != AGES_MOVE_STANCE_CROUCH)
            return false;
    const Blackboard& b = state.blackboard;
    return b.has_floor <= 1u && b.has_nav <= 1u && b.has_nav_floor <= 1u && is_finite(b.nav_timer) &&
           Vec3(b.nav_location).is_finite() && valid_floor(b.floor) && valid_floor(b.nav_floor) &&
           Quat(b.base.rotation).is_finite() && Vec3(b.base.position).is_finite() &&
           Vec3(b.base.contact_local).is_finite() && Vec3(b.base.world_offset).is_finite();
}

}  // namespace sim
}  // namespace move
}  // namespace ages
