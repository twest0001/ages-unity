// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The internal contract between the runtime (src/, our own) and the ported
// simulation (epic/sim, epic/lib, epic/modes). Internal C++: it never crosses the
// ABI. Written by us; the ported code calls it the way it calls ages_core.
//
// The ported side defines, in namespace ages::move::sim:
//   * struct FullState and constexpr uint32_t kSimStateVersion, in
//     epic/sim/sim_state.hpp. FullState is a trivially copyable POD with no
//     pointers and NO implicit padding (state blobs are compared byte for byte):
//     explicit _pad members, and every byte set by init_state.
//   * every function declared at the bottom of this header.
// While epic/sim/sim_state.hpp does not exist, src/sim/ provides a placeholder
// state and a stub simulation (src/sim/stub_*), both chosen with __has_include in
// src/sim/full_state.hpp. Adding epic/sim/sim_state.hpp switches both off, so add
// it in the same commit as definitions of all the functions below.
//
// Rules for the ported side:
//   * every axis comes from Space, every centimetre literal from Units;
//   * a tick depends only on its arguments, the state and the query results
//     (the runtime re-runs a tick from its start state once per round), so no
//     globals, no counters outside FullState, no side effects but EventSink;
//   * zero the whole ages_move_query before filling it (it is compared byte for
//     byte); copy a query result before issuing the next query.
#ifndef AGES_MOVE_SIM_API_HPP
#define AGES_MOVE_SIM_API_HPP

#include <stdint.h>
#include <string.h>

#include "ages/ages_move.h"
#include "ages/core/dmath.hpp"
#include "ages/core/tag_table.hpp"
#include "ages/epic/ages_move_defs.h"

namespace ages {
namespace move {
namespace sim {

// ---- scalars -----------------------------------------------------------------

constexpr float kPi = dmath::kPi;
constexpr float kSmallNumber = 1.0e-8f;
constexpr float kKindaSmallNumber = 1.0e-4f;

inline float abs(float v) { return v < 0.0f ? -v : v; }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float square(float v) { return v * v; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float sqrt(float v) { return dmath::sqrt(v); }
inline float sin(float r) { return dmath::sin(r); }
inline float cos(float r) { return dmath::cos(r); }
inline void sincos(float r, float* s, float* c) { dmath::sincos(r, s, c); }
inline float atan2(float y, float x) { return dmath::atan2(y, x); }
inline float acos(float c)
{
    c = clamp(c, -1.0f, 1.0f);
    return dmath::atan2(sqrt(max(0.0f, 1.0f - c * c)), c);
}
inline float asin(float s)
{
    s = clamp(s, -1.0f, 1.0f);
    return dmath::atan2(s, sqrt(max(0.0f, 1.0f - s * s)));
}
inline bool is_finite(float v) { return __builtin_isfinite(v) != 0; }
inline bool is_nearly_zero(float v, float tolerance = kSmallNumber) { return abs(v) <= tolerance; }

// ---- Vec3 --------------------------------------------------------------------

struct Vec3 {
    float x, y, z;
    Vec3() : x(0.0f), y(0.0f), z(0.0f) {}
    Vec3(float ax, float ay, float az) : x(ax), y(ay), z(az) {}
    Vec3(const ages_vec3& v) : x(v.x), y(v.y), z(v.z) {}
    operator ages_vec3() const { return ages_vec3{x, y, z}; }

    static Vec3 zero() { return Vec3(); }

    Vec3 operator+(const Vec3& o) const { return Vec3(x + o.x, y + o.y, z + o.z); }
    Vec3 operator-(const Vec3& o) const { return Vec3(x - o.x, y - o.y, z - o.z); }
    Vec3 operator-() const { return Vec3(-x, -y, -z); }
    Vec3 operator*(float s) const { return Vec3(x * s, y * s, z * s); }
    Vec3 operator/(float s) const { return Vec3(x / s, y / s, z / s); }
    Vec3& operator+=(const Vec3& o) { return *this = *this + o; }
    Vec3& operator-=(const Vec3& o) { return *this = *this - o; }
    Vec3& operator*=(float s) { return *this = *this * s; }
    Vec3& operator/=(float s) { return *this = *this / s; }
    bool operator==(const Vec3& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const Vec3& o) const { return !(*this == o); }

    float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 cross(const Vec3& o) const
    {
        return Vec3(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x);
    }
    Vec3 mul(const Vec3& o) const { return Vec3(x * o.x, y * o.y, z * o.z); }  // per component
    float size_squared() const { return dot(*this); }
    float size() const { return sqrt(size_squared()); }
    // Zero when the squared length is at or below `tolerance`.
    Vec3 safe_normal(float tolerance = kSmallNumber) const
    {
        const float s = size_squared();
        return s > tolerance ? *this * (1.0f / sqrt(s)) : Vec3();
    }
    bool is_nearly_zero(float tolerance = kKindaSmallNumber) const
    {
        return abs(x) <= tolerance && abs(y) <= tolerance && abs(z) <= tolerance;
    }
    bool is_zero() const { return x == 0.0f && y == 0.0f && z == 0.0f; }
    bool is_finite() const { return sim::is_finite(x) && sim::is_finite(y) && sim::is_finite(z); }
    Vec3 clamped_to_max_size(float max_size) const
    {
        if (max_size < kKindaSmallNumber) return Vec3();
        const float s = size_squared();
        return s > max_size * max_size ? *this * (max_size / sqrt(s)) : *this;
    }
};

inline Vec3 operator*(float s, const Vec3& v) { return v * s; }

// ---- Quat (b applies first in a * b, as the original's quaternion) ------------

struct Quat {
    float x, y, z, w;
    Quat() : x(0.0f), y(0.0f), z(0.0f), w(1.0f) {}
    Quat(float ax, float ay, float az, float aw) : x(ax), y(ay), z(az), w(aw) {}
    Quat(const ages_quat& q) : x(q.x), y(q.y), z(q.z), w(q.w) {}
    operator ages_quat() const { return ages_quat{x, y, z, w}; }

    static Quat identity() { return Quat(); }
    // Right-hand-rule rotation about a unit axis, in the host's own coordinates.
    static Quat from_axis_angle(const Vec3& axis, float radians) { return dmath::quat_axis_angle(axis, radians); }
    // Exponential map: a rotation of |w| radians about w.
    static Quat from_rotation_vector(const Vec3& w)
    {
        const float angle = w.size();
        return angle > kSmallNumber ? from_axis_angle(w / angle, angle) : Quat();
    }
    // Inverse of from_rotation_vector, the shortest rotation. Requires a unit quaternion.
    Vec3 to_rotation_vector() const
    {
        const float sign = w < 0.0f ? -1.0f : 1.0f;
        const Vec3 v(x * sign, y * sign, z * sign);
        const float s = v.size();
        if (s <= kSmallNumber) return v * 2.0f;
        return v * (2.0f * sim::atan2(s, w * sign) / s);
    }

    Quat operator*(const Quat& o) const { return dmath::quat_mul(*this, o); }
    Vec3 rotate(const Vec3& v) const { return dmath::quat_rotate(*this, v); }
    Vec3 unrotate(const Vec3& v) const { return dmath::quat_rotate(inverse(), v); }
    Quat inverse() const { return dmath::quat_conjugate(*this); }  // unit quaternions
    Quat normalized() const { return dmath::quat_normalize(*this); }
    bool is_finite() const
    {
        return sim::is_finite(x) && sim::is_finite(y) && sim::is_finite(z) && sim::is_finite(w);
    }
};

// ---- units -------------------------------------------------------------------

struct Units {
    float meters_per_unit = 1.0f;
    float cm(float centimetres) const { return centimetres * 0.01f / meters_per_unit; }
    float to_cm(float units) const { return units * meters_per_unit * 100.0f; }
    static float deg(float degrees) { return degrees * (kPi / 180.0f); }
};

// ---- space -------------------------------------------------------------------
// The host's axes plus the character's up (from gravity). `forward` and `right`
// are the host's reference axes: identity orientation faces forward. Code that
// needs a third axis uses `right`, never a cross product of up and forward.

struct Space {
    Vec3 up_axis;   // the character's up
    Vec3 host_up;
    Vec3 forward;
    Vec3 right;
    float chirality = 1.0f;  // right == chirality * cross(host_up, forward)

    static Space make(const ages_space& s, const Vec3& gravity)
    {
        Space out;
        out.host_up = s.up;
        out.forward = s.forward;
        out.right = s.right;
        out.chirality = out.right.dot(out.host_up.cross(out.forward)) < 0.0f ? -1.0f : 1.0f;
        const Vec3 down = gravity.safe_normal();
        out.up_axis = down.is_zero() ? out.host_up : -down;
        return out;
    }

    Vec3 up() const { return up_axis; }
    // The part of v along up, and the rest.
    Vec3 vertical(const Vec3& v) const { return up_axis * v.dot(up_axis); }
    Vec3 horizontal(const Vec3& v) const { return v - vertical(v); }

    // The orientation whose up is exactly `up_dir` and whose forward is as close
    // to `forward_hint` as that allows.
    Quat make_frame(const Vec3& forward_hint, const Vec3& up_dir) const
    {
        const Vec3 u = unit_or(up_dir, up_axis);
        Vec3 f = forward_hint - u * forward_hint.dot(u);
        if (f.size_squared() <= kKindaSmallNumber * kKindaSmallNumber) f = forward - u * forward.dot(u);
        if (f.size_squared() <= kKindaSmallNumber * kKindaSmallNumber) f = right - u * right.dot(u);
        f = f.safe_normal();
        return from_basis(u.cross(f) * chirality, u, f);
    }
    // The orientation whose forward is exactly `forward_dir` and whose up is as
    // close to `up_hint` as that allows.
    Quat make_frame_forward(const Vec3& forward_dir, const Vec3& up_hint) const
    {
        const Vec3 f = unit_or(forward_dir, forward);
        Vec3 u = up_hint - f * up_hint.dot(f);
        if (u.size_squared() <= kKindaSmallNumber * kKindaSmallNumber) u = up_axis - f * up_axis.dot(f);
        if (u.size_squared() <= kKindaSmallNumber * kKindaSmallNumber) u = host_up - f * host_up.dot(f);
        if (u.size_squared() <= kKindaSmallNumber * kKindaSmallNumber) u = right - f * right.dot(f);
        u = u.safe_normal();
        return from_basis(u.cross(f) * chirality, u, f);
    }
    // A turn about up. Positive turns forward towards right.
    Quat yaw_about_up(float radians) const { return Quat::from_axis_angle(up_axis, radians * chirality); }

    Vec3 forward_of(const Quat& q) const { return q.rotate(forward); }
    Vec3 right_of(const Quat& q) const { return q.rotate(right); }
    Vec3 up_of(const Quat& q) const { return q.rotate(host_up); }
    // Keeps q's heading, removes pitch and roll relative to up.
    Quat upright(const Quat& q) const { return make_frame(forward_of(q), up_axis); }

private:
    static Vec3 unit_or(const Vec3& v, const Vec3& fallback)
    {
        const Vec3 n = v.safe_normal();
        return n.is_zero() ? fallback : n;
    }
    // Rotation taking (right, host_up, forward) to (r, u, f).
    Quat from_basis(const Vec3& r, const Vec3& u, const Vec3& f) const
    {
        // M = r*right^T + u*host_up^T + f*forward^T
        const float m00 = r.x * right.x + u.x * host_up.x + f.x * forward.x;
        const float m01 = r.x * right.y + u.x * host_up.y + f.x * forward.y;
        const float m02 = r.x * right.z + u.x * host_up.z + f.x * forward.z;
        const float m10 = r.y * right.x + u.y * host_up.x + f.y * forward.x;
        const float m11 = r.y * right.y + u.y * host_up.y + f.y * forward.y;
        const float m12 = r.y * right.z + u.y * host_up.z + f.y * forward.z;
        const float m20 = r.z * right.x + u.z * host_up.x + f.z * forward.x;
        const float m21 = r.z * right.y + u.z * host_up.y + f.z * forward.y;
        const float m22 = r.z * right.z + u.z * host_up.z + f.z * forward.z;
        Quat q;
        const float trace = m00 + m11 + m22;
        if (trace > 0.0f) {
            const float s = sim::sqrt(trace + 1.0f) * 2.0f;
            q = Quat((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s);
        } else if (m00 > m11 && m00 > m22) {
            const float s = sim::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q = Quat(0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s);
        } else if (m11 > m22) {
            const float s = sim::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q = Quat((m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s);
        } else {
            const float s = sim::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q = Quat((m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s);
        }
        return q.normalized();
    }
};

// ---- movement sets (read-only view of a registered set) ------------------------

struct CurveView {
    uint32_t id;
    uint32_t components;    // 1 or 3
    uint32_t sample_count;  // >= 2
    float t0, t1;
    const float* samples;

    // Linear interpolation, clamped at the ends. Unused components are zero.
    Vec3 eval(float t) const
    {
        const float span = t1 - t0;
        const float pos = clamp((t - t0) / span, 0.0f, 1.0f) * float(sample_count - 1u);
        uint32_t i = uint32_t(pos);
        if (i >= sample_count - 1u) i = sample_count - 2u;
        const float a = pos - float(i);
        float out[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t c = 0; c < components; ++c)
            out[c] = lerp(samples[i * components + c], samples[(i + 1u) * components + c], a);
        return Vec3(out[0], out[1], out[2]);
    }
};

struct ModeView {
    uint32_t name_id;
    int32_t kind;          // AGES_MOVE_MODE_*
    ages_tag_set tags;     // extra tags (the kind's own are the ported side's)
    const void* settings;  // never null: the kind's struct in ages_move_defs.h
};

struct SetView {
    const ModeView* modes;
    uint32_t mode_count;
    uint32_t default_mode;  // name id
    const ages_move_common_settings* common;  // never null
    const ages_move_stance_settings* stance;  // never null
    const CurveView* curves;
    uint32_t curve_count;

    // Slot of a mode name id, or -1.
    int32_t find_mode(uint32_t name_id) const
    {
        for (uint32_t i = 0; i < mode_count; ++i)
            if (modes[i].name_id == name_id) return int32_t(i);
        return -1;
    }
    const CurveView* find_curve(uint32_t id) const
    {
        for (uint32_t i = 0; i < curve_count; ++i)
            if (curves[i].id == id) return &curves[i];
        return nullptr;
    }
};

// ---- commands ------------------------------------------------------------------

constexpr uint32_t kMaxCommandParams = 112;  // the largest params struct is 104 bytes

// An ages_move_command as accepted: params copied and checked (size, version,
// finite numbers, referenced modes and curves exist).
struct Command {
    int32_t type;    // AGES_MOVE_CMD_*
    int32_t kind;    // move / effect / modifier kind
    uint32_t id;     // move or modifier id given out by commands_queue, else 0
    uint32_t tag;
    uint32_t mode;
    uint32_t target;
    uint32_t flags;  // AGES_MOVE_CMDF_*
    uint32_t param_size;
    alignas(8) uint8_t params[kMaxCommandParams];

    // The params struct; fields past param_size are zero.
    template <class P>
    P read() const
    {
        static_assert(sizeof(P) <= kMaxCommandParams, "params struct too large");
        P out;
        memset(&out, 0, sizeof(out));
        memcpy(&out, params, param_size < sizeof(P) ? param_size : sizeof(P));
        return out;
    }
};
static_assert(sizeof(Command) == 144, "Command has no padding");
// Ids from commands_queue never have this bit; the simulation sets it on ids it
// makes itself.
constexpr uint32_t kSimIdBit = 0x80000000u;

// ---- events --------------------------------------------------------------------

struct SimEvent {
    int32_t kind;  // AGES_MOVE_EVENT_*
    uint32_t a, b;
    uint32_t _pad0;
    ages_vec3 v0, v1;
    ages_move_hit hit;  // IMPACT only, else zero
};

// Collects one tick's events; the runtime adds character, tick, user and flags.
// Past the capacity events are dropped.
struct EventSink {
    uint32_t count;
    uint32_t _pad0;
    SimEvent events[AGES_MOVE_MAX_EVENTS_PER_TICK];

    void clear() { memset(this, 0, sizeof(*this)); }
    void emit(int32_t kind, uint32_t a = 0, uint32_t b = 0, const Vec3& v0 = Vec3(), const Vec3& v1 = Vec3(),
              const ages_move_hit* hit = nullptr)
    {
        if (count >= AGES_MOVE_MAX_EVENTS_PER_TICK) return;
        SimEvent& e = events[count++];
        e.kind = kind;
        e.a = a;
        e.b = b;
        e.v0 = v0;
        e.v1 = v1;
        if (hit) e.hit = *hit;
    }
};

// ---- collision queries -----------------------------------------------------------

// The only way the simulation asks about the world. The result is real, or the
// runtime's guess when this round has not been answered yet; the caller cannot
// tell. The hook fills character, user, character_index, slot and channel. The
// reference is valid until the next query.
struct QueryHook {
    void* user;
    const ages_move_query_result& (*fn)(void* user, const ages_move_query& q);

    const ages_move_query_result& query(const ages_move_query& q) { return fn(user, q); }
};

// ---- one tick --------------------------------------------------------------------

struct SimTickArgs {
    const SetView* set;
    const ages::TagTable* tags;  // the world's tag hierarchy
    const Space* space;          // up() is this character's
    Units units;
    const ages_move_input* input;
    const Command* commands;     // this tick's, in queue order
    uint32_t command_count;
    const ages_move_body_pose* bodies;  // this tick's poses, sorted by body id
    uint32_t body_count;
    Vec3 gravity;                // units/s^2, never zero
    float dt;                    // seconds
    float step_ms;               // dt * 1000
    double base_time_ms;         // simulation time at the start of the tick
    int64_t tick;
    bool resim;
    ages_move_capsule capsule;   // the character's standing (uncrouched) capsule
    uint32_t flags;              // AGES_MOVE_CHAR_*
    Vec3 plane_normal;           // AGES_MOVE_CHAR_PLANAR
    Vec3 plane_origin;

    const ages_move_body_pose* find_body(uint64_t body) const
    {
        uint32_t lo = 0, hi = body_count;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            if (bodies[mid].body < body) lo = mid + 1;
            else hi = mid;
        }
        return lo < body_count && bodies[lo].body == body ? &bodies[lo] : nullptr;
    }
    // True when `tag` is `query` or (unless exact) one of its descendants.
    bool tag_matches(uint32_t tag, uint32_t query, bool exact) const
    {
        return exact || !tags ? tag == query : tags->matches(tag, query);
    }
};

struct FullState;  // epic/sim/sim_state.hpp (placeholder: src/sim/sim_state.hpp)

// ---- provided by the simulation ---------------------------------------------------

// Advances one tick.
void tick(const SimTickArgs& args, FullState& state, QueryHook& queries, EventSink& events);
// The state of a new character. `desc` is validated: finite, unit orientation
// (zero is replaced by identity), start_mode resolved to a mode of the set.
void init_state(const SetView& set, const Space& space, const ages_move_character_desc& desc, FullState& out);
// The public view of a state.
void to_sync_state(const FullState& state, ages_move_sync_state& out);
// character_set_state: replaces the state outright (moves, modifiers and the
// like are dropped). `sync` is validated and its mode is in the set.
void set_sync_state(const SetView& set, FullState& state, const ages_move_sync_state& sync);
// The capsule as it is now (crouched or not).
ages_move_capsule capsule(const FullState& state);
// character_set_capsule (never while crouched).
void set_capsule(FullState& state, const ages_move_capsule& capsule);
// The tags active on the character (mode, moves, modifiers); returns how many
// there are, writing at most `capacity`.
uint32_t active_tags(const SetView& set, const FullState& state, uint32_t* out, uint32_t capacity);
// Fills a settings struct of ages_move_defs.h (kind: AGES_MOVE_MODE_* or
// AGES_MOVE_SETTINGS_*) with the defaults, in host units and radians. `out`
// starts with its size field set by the caller; only that many bytes are written.
ages_result default_settings(int32_t kind, float meters_per_unit, void* out);
// Value checks on a complete settings struct of `size` bytes (finite, in range).
ages_result validate_settings(int32_t kind, const void* data, uint32_t size);
// A state read from an untrusted blob: false unless the simulation could have
// produced it for this set (counts, indices, kinds, finite numbers).
bool validate_state(const SetView& set, const FullState& state);

}  // namespace sim
}  // namespace move
}  // namespace ages

#endif
