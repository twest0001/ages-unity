// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/InputModifiers.cpp
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Public/InputModifiers.h
//           Engine/Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedPlayerInput.cpp (ApplyModifiers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kHalfPi = 1.57079632679490f;

float sign_of(float x) { return x > 0.f ? 1.f : (x < 0.f ? -1.f : 0.f); }
float min_f(float a, float b) { return a < b ? a : b; }
float max_f(float a, float b) { return a > b ? a : b; }
float clamp01(float x) { return min_f(max_f(x, 0.f), 1.f); }

struct V3 {
    float x, y, z;
};
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 mul(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float len_sq(V3 a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
V3 safe_normal(V3 a)
{
    const float sq = len_sq(a);
    if (sq < kSmall) return {0.f, 0.f, 0.f};
    return mul(a, 1.f / sqrtf(sq));
}

float dead_zone(float v, float lower, float upper)
{
    return min_f(1.f, max_f(0.f, fabsf(v) - lower) / (upper - lower)) * sign_of(v);
}
float unscaled_dead_zone(float v, float lower, float upper)
{
    const float a = fabsf(v);
    return a < lower ? 0.f : min_f(a, upper) * sign_of(v);
}

Value apply_dead_zone(const ages_input_modifier_def& def, const Value& in)
{
    if (in.type == AGES_INPUT_VALUE_BOOL) return in;
    const float lo = def.p[0];
    const float hi = def.p[1];
    const bool unscaled = def.mode == AGES_INPUT_DEADZONE_UNSCALED_RADIAL;
    auto zone = [&](float v) { return unscaled ? unscaled_dead_zone(v, lo, hi) : dead_zone(v, lo, hi); };

    Value out = in;
    if (def.mode == AGES_INPUT_DEADZONE_AXIAL) {
        for (float& c : out.v) c = zone(c);
    } else if (in.type == AGES_INPUT_VALUE_AXIS3) {
        const V3 v = {in.v[0], in.v[1], in.v[2]};
        const V3 r = mul(safe_normal(v), zone(sqrtf(len_sq(v))));
        out.v[0] = r.x;
        out.v[1] = r.y;
        out.v[2] = r.z;
    } else if (in.type == AGES_INPUT_VALUE_AXIS2) {
        const V3 v = {in.v[0], in.v[1], 0.f};
        const V3 r = mul(safe_normal(v), zone(sqrtf(len_sq(v))));
        out.v[0] = r.x;
        out.v[1] = r.y;
        out.v[2] = 0.f;
    } else {
        out.v[0] = zone(in.v[0]);
    }
    return out;
}

// Upstream UInputModifierSmooth with one difference: 5.9 counts samples only
// once the average is non-zero, and sets the average only once there are
// samples, so it never starts. Samples are counted on the current input here.
Value apply_smooth(ModState& st, Value cur, float dt)
{
    auto clear = [&st]() {
        st.zero_time = 0.f;
        st.a[0] = st.a[1] = st.a[2] = 0.f;
        st.samples = 0;
        st.total_time = 0.0083f;
    };
    uint32_t sample_count = 1;
    const bool has_input = magnitude_sq(cur) != 0.f;
    if (has_input) {
        st.total_time += dt;
        st.samples += sample_count;
    }
    if (dt >= 0.25f) {  // abnormally long frame
        clear();
        return cur;
    }
    if (st.samples == 0 || st.total_time <= 0.f) return cur;

    const float sampling_time = st.total_time / float(st.samples);
    Value average = make_value(st.a_type, st.a[0], st.a[1], st.a[2]);
    if (has_input) {
        st.zero_time = 0.f;
        if (magnitude_sq(average) != 0.f && dt < sampling_time * float(sample_count + 1)) {
            const float scale = dt / (sampling_time * float(sample_count));
            for (float& c : cur.v) c *= scale;
            sample_count = 1;
        }
        const float inv = 1.f / float(sample_count);
        for (int i = 0; i < 3; ++i) st.a[i] = cur.v[i] * inv;
        st.a_type = cur.type;
    } else {
        if (st.zero_time < sampling_time) {
            // zero movement may only mean that less than one sample interval has passed
            average = make_value(cur.type, average.v[0], average.v[1], average.v[2]);
            for (int i = 0; i < 3; ++i) st.a[i] = average.v[i];
            st.a_type = cur.type;
            const float scale = dt / sampling_time;
            cur = make_value(cur.type, average.v[0] * scale, average.v[1] * scale, average.v[2] * scale);
        } else {
            clear();
        }
        st.zero_time += dt;
    }
    return cur;
}

// FMath::Interp* (Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h),
// reduced to the alpha they lerp by. Unlike upstream, the circular and ease
// curves clamp their argument, so a speed above 1 cannot produce NaN.
float ease_alpha(int32_t method, float a, float exponent)
{
    auto circ_in = [](float t) { t = clamp01(t); return 1.f - sqrtf(1.f - t * t); };
    auto circ_out = [](float t) { t = clamp01(t) - 1.f; return sqrtf(1.f - t * t); };
    auto ease_in = [exponent](float t) { return powf(clamp01(t), exponent); };
    auto ease_out = [exponent](float t) { return 1.f - powf(1.f - clamp01(t), exponent); };
    auto expo_in = [](float t) { return t == 0.f ? 0.f : powf(2.f, 10.f * (t - 1.f)); };
    auto expo_out = [](float t) { return t == 1.f ? 1.f : 1.f - powf(2.f, -10.f * t); };
    auto sin_in = [](float t) { return 1.f - cosf(t * kHalfPi); };
    auto sin_out = [](float t) { return sinf(t * kHalfPi); };
    auto in_out = [a](auto in, auto out) { return a < 0.5f ? in(a * 2.f) * 0.5f : out(a * 2.f - 1.f) * 0.5f + 0.5f; };

    switch (method) {
    case AGES_INPUT_SMOOTH_CIRCULAR_IN: return circ_in(a);
    case AGES_INPUT_SMOOTH_CIRCULAR_OUT: return circ_out(a);
    case AGES_INPUT_SMOOTH_CIRCULAR_IN_OUT: return in_out(circ_in, circ_out);
    case AGES_INPUT_SMOOTH_EASE_IN: return ease_in(a);
    case AGES_INPUT_SMOOTH_EASE_OUT: return ease_out(a);
    case AGES_INPUT_SMOOTH_EASE_IN_OUT: return in_out(ease_in, ease_out);
    case AGES_INPUT_SMOOTH_EXPO_IN: return expo_in(a);
    case AGES_INPUT_SMOOTH_EXPO_OUT: return expo_out(a);
    case AGES_INPUT_SMOOTH_EXPO_IN_OUT: return in_out(expo_in, expo_out);
    case AGES_INPUT_SMOOTH_SIN_IN: return sin_in(a);
    case AGES_INPUT_SMOOTH_SIN_OUT: return sin_out(a);
    case AGES_INPUT_SMOOTH_SIN_IN_OUT: return in_out(sin_in, sin_out);
    default: return a;
    }
}

Value apply_smooth_delta(const ages_input_modifier_def& def, ModState& st, const Value& in, float dt)
{
    if (in.type == AGES_INPUT_VALUE_BOOL) return in;
    const V3 next = {in.v[0], in.v[1], in.v[2]};
    const V3 old = {st.a[0], st.a[1], st.a[2]};
    const V3 target = safe_normal(sub(next, old));
    st.a[0] = next.x;
    st.a[1] = next.y;
    st.a[2] = next.z;

    V3 delta = {st.b[0], st.b[1], st.b[2]};
    const float speed = def.p[0];
    const V3 to = sub(target, delta);
    if (def.mode == AGES_INPUT_SMOOTH_INTERP_TO) {
        if (speed <= 0.f || len_sq(to) < kKindaSmall) delta = target;
        else delta = add(delta, mul(to, clamp01(dt * speed)));
    } else if (def.mode == AGES_INPUT_SMOOTH_INTERP_CONSTANT_TO) {
        const float len = sqrtf(len_sq(to));
        const float step = speed * dt;
        if (len <= step) delta = target;
        else if (step > 0.f) delta = add(delta, mul(to, step / len));
    } else {
        delta = add(delta, mul(to, ease_alpha(def.mode, speed, def.p[1])));
    }
    st.b[0] = delta.x;
    st.b[1] = delta.y;
    st.b[2] = delta.z;
    return make_value(in.type, delta.x, delta.y, delta.z);
}

// Piecewise linear over (x,y) pairs with x ascending, clamped at both ends.
float curve_value(const float* points, uint32_t count, float x)
{
    if (count == 0) return 0.f;
    if (x <= points[0]) return points[1];
    for (uint32_t i = 1; i < count; ++i) {
        const float x1 = points[i * 2];
        if (x <= x1) {
            const float x0 = points[i * 2 - 2];
            const float y0 = points[i * 2 - 1];
            const float y1 = points[i * 2 + 1];
            return x1 > x0 ? y0 + (y1 - y0) * ((x - x0) / (x1 - x0)) : y1;
        }
    }
    return points[count * 2 - 1];
}

// Components an axis curve or exponent applies to.
int axes_of(int32_t type) { return type == AGES_INPUT_VALUE_AXIS3 ? 3 : (type == AGES_INPUT_VALUE_AXIS2 ? 2 : 1); }

Value to_world(const State& s, const Value& in)
{
    if (in.type == AGES_INPUT_VALUE_AXIS2) return make_value(in.type, in.v[1], in.v[0], 0.f);  // (forward, right)
    if (in.type != AGES_INPUT_VALUE_AXIS3) return in;
    // Device X is right, device Y is up, device Z is forward.
    const ages_space& sp = s.host.space();
    const float x = in.v[0], y = in.v[1], z = in.v[2];
    return make_value(in.type, sp.right.x * x + sp.up.x * y + sp.forward.x * z,
                      sp.right.y * x + sp.up.y * y + sp.forward.y * z,
                      sp.right.z * x + sp.up.z * y + sp.forward.z * z);
}

Value swizzle(int32_t order, const Value& in)
{
    const float x = in.v[0], y = in.v[1], z = in.v[2];
    switch (order) {
    case AGES_INPUT_SWIZZLE_YXZ: return make_value(in.type, y, x, z);
    case AGES_INPUT_SWIZZLE_ZYX: return make_value(in.type, z, y, x);
    case AGES_INPUT_SWIZZLE_XZY: return make_value(in.type, x, z, y);
    case AGES_INPUT_SWIZZLE_YZX: return make_value(in.type, y, z, x);
    case AGES_INPUT_SWIZZLE_ZXY: return make_value(in.type, z, x, y);
    default: return in;
    }
}

Value modify(const State& s, const Player& p, ModInst& m, const Value& in, float dt)
{
    const ages_input_modifier_def& def = m.def;
    Value out = in;
    switch (def.type) {
    case AGES_INPUT_MOD_DEADZONE:
        return apply_dead_zone(def, in);
    case AGES_INPUT_MOD_SCALAR:
        if (in.type != AGES_INPUT_VALUE_BOOL)
            for (int i = 0; i < 3; ++i) out.v[i] *= def.p[i];
        return out;
    case AGES_INPUT_MOD_SCALE_BY_DT:
        if (in.type != AGES_INPUT_VALUE_BOOL)
            for (float& c : out.v) c *= dt;
        return out;
    case AGES_INPUT_MOD_NEGATE:
        if (def.flags & AGES_INPUT_NEGATE_X) out.v[0] = -out.v[0];
        if (def.flags & AGES_INPUT_NEGATE_Y) out.v[1] = -out.v[1];
        if (def.flags & AGES_INPUT_NEGATE_Z) out.v[2] = -out.v[2];
        return out;
    case AGES_INPUT_MOD_SMOOTH:
        return apply_smooth(m.state, in, dt);
    case AGES_INPUT_MOD_SMOOTH_DELTA:
        return apply_smooth_delta(def, m.state, in, dt);
    case AGES_INPUT_MOD_CURVE_EXP:
        if (in.type != AGES_INPUT_VALUE_BOOL) {
            for (int i = 0; i < axes_of(in.type); ++i) {
                if (def.p[i] != 1.f) out.v[i] = sign_of(out.v[i]) * powf(fabsf(out.v[i]), def.p[i]);
            }
        }
        return out;
    case AGES_INPUT_MOD_CURVE_USER: {
        const float* points = m.curves ? m.curves + def.curve_first : nullptr;
        for (int i = 0; i < axes_of(in.type); ++i) {
            out.v[i] = points ? curve_value(points, def.curve_count[i], out.v[i]) : 0.f;
            if (points) points += size_t(def.curve_count[i]) * 2;
        }
        return out;
    }
    case AGES_INPUT_MOD_FOV_SCALE: {
        float scale = def.p[0];
        if (def.mode == AGES_INPUT_FOV_ANGLE) scale *= p.params.fov * (180.f / kPi);
        else scale *= tanf(p.params.fov * 0.5f) / tanf(40.f * (kPi / 180.f));
        for (float& c : out.v) c *= scale;
        return out;
    }
    case AGES_INPUT_MOD_TO_WORLD:
        return to_world(s, in);
    case AGES_INPUT_MOD_SWIZZLE:
        return swizzle(def.mode, in);
    default:
        return out;
    }
}

}  // namespace

Value apply_modifiers(const State& s, const Player& p, ModInst* mods, uint32_t count, Value value, float dt)
{
    const int32_t type = value.type;
    for (uint32_t i = 0; i < count; ++i) {
        const Value out = modify(s, p, mods[i], value, dt);
        value = make_value(type, out.v[0], out.v[1], out.v[2]);
    }
    return value;
}

}  // namespace input
}  // namespace ages
