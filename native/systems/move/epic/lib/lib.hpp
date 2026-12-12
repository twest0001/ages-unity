// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Mover/Source/Mover/Public/MoveLibrary/{MovementUtils,AsyncMovementUtils,FloorQueryUtils,GroundMovementUtils,
//   AirMovementUtils,BasedMovementUtils,MovementMixer}.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shared declarations of the ported library (epic/lib).
#ifndef AGES_MOVE_EPIC_LIB_HPP
#define AGES_MOVE_EPIC_LIB_HPP

#include "epic/sim/sim_state.hpp"

namespace ages {
namespace move {
namespace sim {

// Distances of the original, in centimetres.
constexpr float kMinFloorDistCm = 1.9f;
constexpr float kMaxFloorDistCm = 2.4f;
constexpr float kSweepEdgeRejectCm = 0.15f;
constexpr float kSmallMoveCm = 1.0e-3f;
constexpr float kVerticalSlopeDot = 0.001f;

// What every part of one tick needs.
struct Ctx {
    const SimTickArgs& args;
    FullState& state;
    QueryHook& queries;
    EventSink& events;
    const Space& space;
    Vec3 up;

    float cm(float centimetres) const { return args.units.cm(centimetres); }
    bool planar() const { return (args.flags & AGES_MOVE_CHAR_PLANAR) != 0u; }
    // Planar constraint (no-ops without it).
    Vec3 constrain_direction(const Vec3& v) const
    {
        return planar() ? v - args.plane_normal * v.dot(args.plane_normal) : v;
    }
    Vec3 constrain_normal(const Vec3& n) const { return planar() ? constrain_direction(n).safe_normal() : n; }
    Vec3 constrain_location(const Vec3& p) const
    {
        return planar() ? p - args.plane_normal * (p - args.plane_origin).dot(args.plane_normal) : p;
    }
};

// The character's collision capsule.
struct Shape {
    float radius;
    float half_height;
};

inline Vec3 plane_project(const Vec3& v, const Vec3& normal) { return v - normal * v.dot(normal); }
// Projects onto the plane; keeps v's length when maintain is set.
inline Vec3 constrain_to_plane(const Vec3& v, const Vec3& normal, bool maintain)
{
    const Vec3 p = plane_project(v, normal);
    return maintain ? p.safe_normal() * v.size() : p;
}
// The part of v across up, plus `value` along up.
inline Vec3 with_vertical(const Vec3& v, const Vec3& up, float value) { return plane_project(v, up) + up * value; }

// The movement of one substep, for the velocity it implies. Steps marked not
// relevant (depenetration, floor adjustment) do not count.
struct MoveRecord {
    Vec3 relevant;
    bool locked;
    bool locked_value;
    MoveRecord() : locked(false), locked_value(false) {}
    void lock(bool value)
    {
        locked = true;
        locked_value = value;
    }
    void unlock() { locked = false; }
    void append(const Vec3& delta, bool is_relevant)
    {
        if (locked ? locked_value : is_relevant) relevant += delta;
    }
};

// ---- queries (queries.cpp) ---------------------------------------------------
void init_hit(Hit& hit, const Vec3& start, const Vec3& end);
// Where the swept shape was at hit.time.
inline Vec3 location_at(const Hit& hit, float time) { return hit.trace_start + (hit.trace_end - hit.trace_start) * time; }
ages_move_hit to_abi_hit(const Hit& hit);
// Multi-hit capsule sweep with the original's pull-back and hit selection.
// False when blocked at the very start.
bool test_move(Ctx& ctx, const Shape& shape, const Vec3& start, const Vec3& target, const Quat& rotation, bool never_ignore,
               uint64_t ignore_body, Hit& hit);
// First blocking hit of a sweep (kind: AGES_MOVE_QUERY_SWEEP_CAPSULE or _BOX), no pull-back.
bool sweep_first(Ctx& ctx, int32_t kind, const Vec3& start, const Vec3& end, const Quat& rotation, const Shape& shape,
                 const Vec3& box_half, Hit& hit);
bool line_trace(Ctx& ctx, const Vec3& start, const Vec3& end, Hit& hit);
bool overlap_blocked(Ctx& ctx, const Vec3& position, const Quat& rotation, const Shape& shape, uint32_t flags);
void emit_impact(Ctx& ctx, const Hit& hit, const Vec3& attempted);

// ---- movement (movement.cpp) ---------------------------------------------------
struct VelocityParams {
    Vec3 initial_velocity;
    Vec3 direction_intent;  // DirectionalIntent input
    Vec3 move_input;        // Velocity input
    int32_t input_type;
    float max_speed, acceleration, deceleration, friction, turning_boost;
    bool use_acceleration_for_velocity_move;
    bool analog_speed_proportional;  // AGES addition (see ages_move_defs.h)
    float dt;
};
Vec3 compute_velocity(const VelocityParams& params);
Vec3 direction_intent(const Vec3& move_input, int32_t input_type, float max_speed);
Vec3 compute_angular_velocity(const Quat& from, const Quat& to, float dt, float turning_rate);
Quat apply_angular_velocity(const Quat& from, const Vec3& angular_velocity, float dt);
bool rotations_differ(const Quat& a, const Quat& b);
Quat slerp(const Quat& a, const Quat& b, float t);

bool test_depenetrating_move(Ctx& ctx, const Shape& shape, const Vec3& start, const Vec3& target, const Quat& rotation,
                             Hit& hit, MoveRecord& record);
Vec3 compute_slide_delta(const Ctx& ctx, const Vec3& delta, float pct, const Vec3& normal);
Vec3 two_wall_adjust(const Ctx& ctx, const Vec3& delta, const Hit& hit, const Vec3& old_normal);
float test_sliding_move(Ctx& ctx, const Shape& shape, const Vec3& delta, const Vec3& location_at_hit, const Quat& rotation,
                        Hit& hit, MoveRecord& record);

// ---- floor (floor.cpp) ---------------------------------------------------------
struct FloorParams {
    float sweep_distance;
    float max_walk_slope_cos;
    bool use_flat_base;
    float perch_radius_threshold;
};
FloorParams floor_params(const ages_move_common_settings& common);
void clear_floor(FloorResult& floor);
bool is_walkable(const Ctx& ctx, const Hit& hit, float max_walk_slope_cos);
bool within_edge_tolerance(const Ctx& ctx, const Vec3& capsule_location, const Vec3& impact, float radius);
void find_floor(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& location, FloorResult& out);

// ---- ground (ground.cpp) -------------------------------------------------------
Vec3 deflect_onto_ramp(const Ctx& ctx, const Vec3& delta, const Hit& hit, float max_walk_slope_cos, bool from_line_trace);
float test_grounded_slide(Ctx& ctx, const Shape& shape, const Vec3& delta, const Vec3& location_at_hit, const Quat& rotation,
                          Hit& hit, float max_walk_slope_cos, float max_step_height, MoveRecord& record);
Vec3 adjust_to_floor(Ctx& ctx, const Shape& shape, const Vec3& location, const Quat& rotation, float max_walk_slope_cos,
                     bool push_away_only, FloorResult& floor, MoveRecord& record);
// Returns the share of `delta` covered (0 = could not step up); out_location and
// out_floor are set when it is above 0.
float step_over(Ctx& ctx, const Shape& shape, const FloorParams& floor_settings, float max_step_height, const Vec3& delta,
                const Vec3& location_at_hit, const Quat& rotation, const Hit& move_hit, const FloorResult& floor,
                FloorResult& out_floor, Vec3& out_location, MoveRecord& record);

// ---- air (air.cpp) -------------------------------------------------------------
bool is_valid_landing_spot(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& location, const Hit& hit,
                           FloorResult& out_floor);
float test_falling_slide(Ctx& ctx, const FloorParams& params, const Shape& shape, const Vec3& delta,
                         const Vec3& location_at_hit, const Quat& rotation, Hit& hit, FloorResult& landing, MoveRecord& record);

// ---- based movement (based.cpp) ------------------------------------------------
Vec3 base_point_velocity(const ages_move_body_pose& pose, const Vec3& point);
// Records `floor`'s dynamic body as the base under `location`; false if none.
bool base_from_floor(const Ctx& ctx, const FloorResult& floor, const Vec3& location, BaseInfo& out);
// Carries the character with the base it stood on, before the modes run.
void update_based_movement(Ctx& ctx, const Shape& shape, const ages_move_common_settings& common);
void clear_base(FullState& state);
// Velocity of the base recorded in the state at `point`, zero without one.
Vec3 current_base_velocity(const Ctx& ctx, const Vec3& point);

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
