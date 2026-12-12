// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/RigVM/Source/RigVM/Private/RigVMFunctions/Simulation/RigVMFunction_Accumulate.cpp,
//           RigVMFunction_DeltaFromPrevious.cpp, RigVMFunction_Verlet.cpp, RigVMFunction_Timeline.cpp,
//           Private/RigVMFunctions/Math/RigVMMathLibrary.cpp (FRigVMSimPoint::IntegrateVerlet),
//           Private/RigVMFunctions/Math/RigVMFunction_Noise.cpp, RigVMFunction_Random.cpp,
//           Private/RigVMFunctions/Simulation/RigVMFunction_AlphaInterp.cpp,
//           Engine/Source/Runtime/Engine/Private/Animation/InputScaleBias.cpp (FInputScaleBiasClamp::ApplyTo),
//           Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h (FInterpTo, GetRangePct),
//           Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp (PerlinNoise1D and its permutation table),
//           and the defaults in the matching public headers
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Time-dependent nodes. Their state is per instance and per loop slice, zeroed
// on reset. Delta time is Node::ex->delta_time. Pins are in the source's order of
// meaning; Initial values apply on the first run.

#include "ages/animcore/space.hpp"
#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {
namespace {

using namespace ages::anim;

constexpr float kSmall = 1e-8f;

float dt(const Node& n) { return n.ex->delta_time; }
float F(const Node& n, uint32_t pin) { return n.get<float>(pin); }
bool B(const Node& n, uint32_t pin) { return n.get<uint32_t>(pin) != 0; }
ages_vec3 V(const Node& n, uint32_t pin) { return n.get<ages_vec3>(pin); }
ages_quat Q(const Node& n, uint32_t pin) { return n.get<ages_quat>(pin); }
float min1(float a, float b) { return a < b ? a : b; }
float max1(float a, float b) { return a > b ? a : b; }
float unit(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
ages_vec3 mul3(ages_vec3 a, ages_vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
ages_vec3 one3() { return {1.0f, 1.0f, 1.0f}; }
ages_quat identity_quat() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

// State: a flag and the value, padded to a multiple of 8 bytes.
template <class T>
struct alignas(8) Held {
    uint32_t initialized;
    T value;
};

template <class T>
Held<T>* held(const Node& n)
{
    return reinterpret_cast<Held<T>*>(n.state());
}

// The accumulated value, starting from `initial`.
template <class T>
T start(Held<T>* s, const T& initial)
{
    if (!s->initialized) {
        s->initialized = 1;
        s->value = initial;
    }
    return s->value;
}

/* ---- accumulate: initial, input, [flags], result --------------------------------- */
// initial, increment, integrate_delta_time, result
void add_float(const Node& n)
{
    auto* s = held<float>(n);
    float v = start(s, F(n, 0));
    v += F(n, 1) * (B(n, 2) ? dt(n) : 1.0f);
    s->value = v;
    n.set<float>(3, v);
}
void add_vec3(const Node& n)
{
    auto* s = held<ages_vec3>(n);
    ages_vec3 v = start(s, V(n, 0));
    v = dmath::add(v, dmath::scale(V(n, 1), B(n, 2) ? dt(n) : 1.0f));
    s->value = v;
    n.set<ages_vec3>(3, v);
}
// initial, multiplier, integrate_delta_time, result
void mul_float(const Node& n)
{
    auto* s = held<float>(n);
    float v = start(s, F(n, 0));
    float factor = F(n, 1);
    if (B(n, 2)) factor = 1.0f + (factor - 1.0f) * dt(n);
    v *= factor;
    s->value = v;
    n.set<float>(3, v);
}
void mul_vec3(const Node& n)
{
    auto* s = held<ages_vec3>(n);
    ages_vec3 v = start(s, V(n, 0));
    ages_vec3 factor = V(n, 1);
    if (B(n, 2)) factor = dmath::lerp(one3(), factor, dt(n));
    v = mul3(v, factor);
    s->value = v;
    n.set<ages_vec3>(3, v);
}
// initial, multiplier, integrate_delta_time, flip_order, result
void mul_quat(const Node& n)
{
    auto* s = held<ages_quat>(n);
    ages_quat v = start(s, Q(n, 0));
    ages_quat factor = Q(n, 1);
    if (B(n, 2)) factor = quat_slerp(identity_quat(), factor, dt(n));
    v = B(n, 3) ? factor * v : v * factor;
    s->value = v;
    n.set<ages_quat>(4, v);
}
void mul_transform(const Node& n)
{
    auto* s = held<ages_transform>(n);
    Transform v = Transform::from(start(s, n.get<ages_transform>(0)));
    ages_transform factor = n.get<ages_transform>(1);
    if (B(n, 2)) {
        factor.pos = dmath::lerp(one3(), factor.pos, dt(n));  // from one, as the source does
        factor.rot = quat_slerp(identity_quat(), factor.rot, dt(n));
        factor.scale = dmath::lerp(one3(), factor.scale, dt(n));
    }
    const Transform f = Transform::from(factor);
    v = B(n, 3) ? f * v : v * f;
    s->value = v.to_ages();
    n.set<ages_transform>(4, s->value);
}

// initial, target, blend, integrate_delta_time, result
float blend_alpha(const Node& n) { return unit(B(n, 3) ? dt(n) * F(n, 2) : F(n, 2)); }
void lerp_float(const Node& n)
{
    auto* s = held<float>(n);
    float v = start(s, F(n, 0));
    v += (F(n, 1) - v) * blend_alpha(n);
    s->value = v;
    n.set<float>(4, v);
}
void lerp_vec3(const Node& n)
{
    auto* s = held<ages_vec3>(n);
    const ages_vec3 v = dmath::lerp(start(s, V(n, 0)), V(n, 1), blend_alpha(n));
    s->value = v;
    n.set<ages_vec3>(4, v);
}
void lerp_quat(const Node& n)
{
    auto* s = held<ages_quat>(n);
    const ages_quat v = quat_slerp(start(s, Q(n, 0)), Q(n, 1), blend_alpha(n));
    s->value = v;
    n.set<ages_quat>(4, v);
}
void lerp_transform(const Node& n)
{
    auto* s = held<ages_transform>(n);
    ages_transform v = start(s, n.get<ages_transform>(0));
    const ages_transform target = n.get<ages_transform>(1);
    const float a = blend_alpha(n);
    v.pos = dmath::lerp(v.pos, target.pos, a);
    v.rot = quat_slerp(v.rot, target.rot, a);
    v.scale = dmath::lerp(v.scale, target.scale, a);
    s->value = v;
    n.set<ages_transform>(4, v);
}

/* ---- ranges: value, minimum, maximum -------------------------------------------- */
struct alignas(8) FloatRange {
    uint32_t initialized;
    float lo, hi;
};
void range_float(const Node& n)
{
    FloatRange* s = reinterpret_cast<FloatRange*>(n.state());
    const float v = F(n, 0);
    if (!s->initialized) *s = FloatRange{1, v, v};
    s->lo = min1(s->lo, v);
    s->hi = max1(s->hi, v);
    n.set<float>(1, s->lo);
    n.set<float>(2, s->hi);
}
struct alignas(8) VecRange {
    uint32_t initialized;
    ages_vec3 lo, hi;
};
void range_vec3(const Node& n)
{
    VecRange* s = reinterpret_cast<VecRange*>(n.state());
    const ages_vec3 v = V(n, 0);
    if (!s->initialized) *s = VecRange{1, v, v};
    s->lo = {min1(s->lo.x, v.x), min1(s->lo.y, v.y), min1(s->lo.z, v.z)};
    s->hi = {max1(s->hi.x, v.x), max1(s->hi.y, v.y), max1(s->hi.z, v.z)};
    n.set<ages_vec3>(1, s->lo);
    n.set<ages_vec3>(2, s->hi);
}

/* ---- delta from previous: value, delta, previous --------------------------------- */
// The source gives previous - value for numbers and vectors; kept as it is.
void delta_float(const Node& n)
{
    auto* s = held<float>(n);
    const float v = F(n, 0);
    const float previous = start(s, v);
    n.set<float>(1, previous - v);
    n.set<float>(2, previous);
    if (absf(dt(n)) > kSmall) s->value = v;
}
void delta_vec3(const Node& n)
{
    auto* s = held<ages_vec3>(n);
    const ages_vec3 v = V(n, 0);
    const ages_vec3 previous = start(s, v);
    n.set<ages_vec3>(1, dmath::sub(previous, v));
    n.set<ages_vec3>(2, previous);
    if (absf(dt(n)) > kSmall) s->value = v;
}
void delta_quat(const Node& n)
{
    auto* s = held<ages_quat>(n);
    const ages_quat v = Q(n, 0);
    const ages_quat previous = start(s, v);
    const ages_quat inverse = {-previous.x, -previous.y, -previous.z, previous.w};
    n.set<ages_quat>(1, inverse * v);
    n.set<ages_quat>(2, previous);
    if (absf(dt(n)) > kSmall) s->value = v;
}
void delta_transform(const Node& n)
{
    auto* s = held<ages_transform>(n);
    const ages_transform v = n.get<ages_transform>(0);
    const ages_transform previous = start(s, v);
    n.set<ages_transform>(1, Transform::from(v).relative_to(Transform::from(previous)).to_ages());
    n.set<ages_transform>(2, previous);
    if (absf(dt(n)) > kSmall) s->value = v;
}

/* ---- verlet: target, strength, damp, blend, force, position, velocity, acceleration */
struct alignas(8) VerletState {
    uint32_t initialized;
    ages_vec3 position;
    ages_vec3 velocity;
    ages_vec3 acceleration;
};
void verlet_vec3(const Node& n)
{
    VerletState* s = reinterpret_cast<VerletState*>(n.state());
    const ages_vec3 target = V(n, 0);
    if (!s->initialized) *s = VerletState{1, target, {0, 0, 0}, {0, 0, 0}};
    const float step = dt(n);
    if (step > kSmall) {
        const float strength = max1(F(n, 1), 0.0001f);
        const ages_vec3 force = dmath::add(dmath::scale(dmath::sub(target, s->position), strength),
                                           dmath::scale(V(n, 4), step * 60.0f));
        const ages_vec3 previous = s->velocity;
        // Unit mass.
        const ages_vec3 blended = dmath::lerp(previous, force, unit(F(n, 3) * step));
        s->velocity = dmath::scale(blended, unit(1.0f - F(n, 2)));
        s->position = dmath::add(s->position, dmath::scale(s->velocity, step));
        s->acceleration = dmath::scale(dmath::sub(s->velocity, previous), 1.0f / step);
    }
    n.set<ages_vec3>(5, s->position);
    n.set<ages_vec3>(6, s->velocity);
    n.set<ages_vec3>(7, s->acceleration);
}

/* ---- time ------------------------------------------------------------------------ */
// speed, time
void timeline(const Node& n)
{
    auto* s = held<float>(n);
    const float t = start(s, 0.0f) + dt(n) * F(n, 0);
    s->value = t;
    n.set<float>(1, t);
}

struct alignas(8) LoopState {
    uint32_t initialized;
    float absolute, relative;
    int32_t iterations;
};
// speed, duration, normalize, absolute, relative, flip_flop, even
void time_loop(const Node& n)
{
    LoopState* s = reinterpret_cast<LoopState*>(n.state());
    if (!s->initialized) *s = LoopState{1, 0.0f, 0.0f, 0};
    const float duration = F(n, 1);
    const float clamped = max1(duration, 0.0001f);
    const float increment = dt(n) * F(n, 0);
    s->absolute += increment;
    s->relative += increment;
    // The source subtracts in a loop; this bounds the time for a huge step.
    if (s->relative > clamped) {
        float turns = __builtin_ceilf(s->relative / clamped) - 1.0f;
        if (turns > 1e9f) turns = 1e9f;
        s->relative -= turns * clamped;
        s->iterations = static_cast<int32_t>(static_cast<uint32_t>(s->iterations) + static_cast<uint32_t>(turns));
    }
    float relative = s->relative;
    const bool even = (s->iterations & 1) == 0;
    float flip = even ? relative : duration - relative;
    if (B(n, 2)) {
        relative /= clamped;
        flip /= clamped;
    }
    n.set<float>(3, s->absolute);
    n.set<float>(4, relative);
    n.set<float>(5, flip);
    n.set<uint32_t>(6, even ? 1u : 0u);
}

/* ---- noise --------------------------------------------------------------------- */
const uint8_t kPerlin[256] = {
    63, 9, 212, 205, 31, 128, 72, 59, 137, 203, 195, 170, 181, 115, 165, 40, 116, 139, 175, 225,
    132, 99, 222, 2, 41, 15, 197, 93, 169, 90, 228, 43, 221, 38, 206, 204, 73, 17, 97, 10,
    96, 47, 32, 138, 136, 30, 219, 78, 224, 13, 193, 88, 134, 211, 7, 112, 176, 19, 106, 83,
    75, 217, 85, 0, 98, 140, 229, 80, 118, 151, 117, 251, 103, 242, 81, 238, 172, 82, 110, 4,
    227, 77, 243, 46, 12, 189, 34, 188, 200, 161, 68, 76, 171, 194, 57, 48, 247, 233, 51, 105,
    5, 23, 42, 50, 216, 45, 239, 148, 249, 84, 70, 125, 108, 241, 62, 66, 64, 240, 173, 185,
    250, 49, 6, 37, 26, 21, 244, 60, 223, 255, 16, 145, 27, 109, 58, 102, 142, 253, 120, 149,
    160, 124, 156, 79, 186, 135, 127, 14, 121, 22, 65, 54, 153, 91, 213, 174, 24, 252, 131, 192,
    190, 202, 208, 35, 94, 231, 56, 95, 183, 163, 111, 147, 25, 67, 36, 92, 236, 71, 166, 1,
    187, 100, 130, 143, 237, 178, 158, 104, 184, 159, 177, 52, 214, 230, 119, 87, 114, 201, 179, 198,
    3, 248, 182, 39, 11, 152, 196, 113, 20, 232, 69, 141, 207, 234, 53, 86, 180, 226, 74, 150,
    218, 29, 133, 8, 44, 123, 28, 146, 89, 101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129,
    33, 18, 209, 61, 191, 199, 157, 245, 55, 164, 167, 215, 246, 144, 107, 235,
};

// 1D Perlin noise in (-1, 1).
float perlin1(float x)
{
    if (!(x > -1e9f && x < 1e9f)) return 0.0f;  // also NaN: the integer cell would be undefined
    const float cell = __builtin_floorf(x);
    const uint32_t i = static_cast<uint32_t>(static_cast<int32_t>(cell)) & 255u;
    x -= cell;
    // The source's scales: -1, -7/8 .. -1/8, 1/8 .. 7/8, 1.
    auto gradient = [](uint32_t hash, float at) {
        const int32_t k = static_cast<int32_t>(hash & 15u);
        return static_cast<float>(k < 8 ? k - 8 : k - 7) / 8.0f * at;
    };
    const float u = x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
    const float a = gradient(kPerlin[i], x), b = gradient(kPerlin[(i + 1u) & 255u], x - 1.0f);
    return 2.0f * (a + u * (b - a));
}

struct alignas(8) NoiseState {
    float time[3];
};

// value, speed, frequency, minimum, maximum, result
void noise_float(const Node& n)
{
    NoiseState* s = reinterpret_cast<NoiseState*>(n.state());
    const float noise = perlin1(F(n, 0) * F(n, 2) + s->time[0]) + 0.5f;
    n.set<float>(5, F(n, 3) + (F(n, 4) - F(n, 3)) * noise);
    s->time[0] += F(n, 1) * dt(n);
}

// value, speed, frequency, minimum, maximum, result
void noise_vec3(const Node& n)
{
    NoiseState* s = reinterpret_cast<NoiseState*>(n.state());
    const ages_vec3 value = V(n, 0), speed = V(n, 1), frequency = V(n, 2);
    const float low = F(n, 3), range = F(n, 4) - low;
    ages_vec3 result;
    result.x = low + range * (perlin1(value.x * frequency.x + s->time[0]) + 0.5f);
    result.y = low + range * (perlin1(value.y * frequency.y + s->time[1]) + 0.5f);
    result.z = low + range * (perlin1(value.z * frequency.z + s->time[2]) + 0.5f);
    n.set<ages_vec3>(5, result);
    s->time[0] += speed.x * dt(n);
    s->time[1] += speed.y * dt(n);
    s->time[2] += speed.z * dt(n);
}

/* ---- random -------------------------------------------------------------------- */
// A new value every `duration` seconds (0 = every run, negative = never again).
// A changed seed restarts the sequence.
struct alignas(8) RandomState {
    uint32_t initialized;
    int32_t base_seed;
    uint32_t seed;
    float time_left;
    ages_vec3 last;
    int32_t last_int;
};

uint32_t step_seed(uint32_t& seed) { return seed = seed * 196314165u + 907633515u; }

// [0, 1): the low 23 bits as the mantissa of a float in [1, 2).
float random_unit(uint32_t& seed)
{
    return __builtin_bit_cast(float, 0x3f800000u | (step_seed(seed) & 0x007fffffu)) - 1.0f;
}

// True when a new value is due; otherwise the caller repeats the last one.
bool random_due(const Node& n, RandomState& s)
{
    const int32_t seed = n.get<int32_t>(0);
    if (!s.initialized || seed != s.base_seed) {
        s.initialized = 1;
        s.base_seed = seed;
        s.seed = static_cast<uint32_t>(seed);
    }
    s.time_left -= dt(n);
    if (s.time_left > 0.0f) return false;
    const float duration = F(n, 3);
    s.time_left = duration < -kSmall ? __FLT_MAX__ : duration;
    return true;
}

// seed, minimum, maximum, duration, result
void random_float(const Node& n)
{
    RandomState& s = *reinterpret_cast<RandomState*>(n.state());
    if (random_due(n, s)) s.last.x = F(n, 1) + (F(n, 2) - F(n, 1)) * random_unit(s.seed);
    n.set<float>(4, s.last.x);
}

// seed, minimum, maximum, duration, result
void random_int(const Node& n)
{
    RandomState& s = *reinterpret_cast<RandomState*>(n.state());
    if (random_due(n, s)) {
        const int32_t low = n.get<int32_t>(1), high = n.get<int32_t>(2);
        const uint64_t span = high > low ? static_cast<uint64_t>(static_cast<int64_t>(high) - low) : 0u;
        const uint64_t pick = step_seed(s.seed) % (span + 1u);
        s.last_int = static_cast<int32_t>(static_cast<int64_t>(low) + static_cast<int64_t>(pick));
    }
    n.set<int32_t>(4, s.last_int);
}

// seed, minimum, maximum, duration, result
void random_vec3(const Node& n)
{
    RandomState& s = *reinterpret_cast<RandomState*>(n.state());
    if (random_due(n, s)) {
        const float low = F(n, 1), range = F(n, 2) - low;
        s.last.x = low + range * random_unit(s.seed);
        s.last.y = low + range * random_unit(s.seed);
        s.last.z = low + range * random_unit(s.seed);
    }
    n.set<ages_vec3>(4, s.last);
}

/* ---- alpha interp -------------------------------------------------------------- */
// value, map_range, in_minimum, in_maximum, out_minimum, out_maximum, scale,
// bias, clamp_result, clamp_minimum, clamp_maximum, interp_result,
// interp_speed_increasing, interp_speed_decreasing, result
void alpha_interp(const Node& n)
{
    auto* s = held<float>(n);
    float v = F(n, 0);
    if (B(n, 1)) {
        const float low = F(n, 2), high = F(n, 3), divisor = high - low;
        const float percent = (divisor < kSmall && divisor > -kSmall) ? (v >= high ? 1.0f : 0.0f) : (v - low) / divisor;
        v = F(n, 4) + (F(n, 5) - F(n, 4)) * percent;
    }
    v = v * F(n, 6) + F(n, 7);
    if (B(n, 8)) v = v < F(n, 9) ? F(n, 9) : v > F(n, 10) ? F(n, 10) : v;
    if (B(n, 11)) {
        if (s->initialized) {
            const float speed = v >= s->value ? F(n, 12) : F(n, 13);
            const float distance = v - s->value;
            if (speed > 0.0f && distance * distance >= kSmall) v = s->value + distance * unit(dt(n) * speed);
        }
        s->value = v;
    }
    s->initialized = 1;
    n.set<float>(14, v);
}

#define IN_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {}}
#define DEF_(name, type, ...) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_INPUT, 0, {__VA_ARGS__}}
#define OUT_(name, type) {name, AGES_RIGVM_TYPE_##type, AGES_RIGVM_PIN_OUTPUT, 0, {}}
#define ONE_ 0x3f800000u
#define QUAT_ID_ 0, 0, 0, ONE_
#define XFORM_ID_ 0, 0, 0, ONE_, 0, 0, 0, 0, ONE_, ONE_, ONE_, 0
#define SIG(id, ...) const PinDef id[] = {__VA_ARGS__};

SIG(ADD_F, IN_("initial", FLOAT), IN_("increment", FLOAT), IN_("integrate_delta_time", BOOL), OUT_("result", FLOAT))
SIG(ADD_V, IN_("initial", VEC3), IN_("increment", VEC3), IN_("integrate_delta_time", BOOL), OUT_("result", VEC3))
SIG(MUL_F, DEF_("initial", FLOAT, ONE_), DEF_("multiplier", FLOAT, ONE_), IN_("integrate_delta_time", BOOL),
    OUT_("result", FLOAT))
SIG(MUL_V, DEF_("initial", VEC3, ONE_, ONE_, ONE_), DEF_("multiplier", VEC3, ONE_, ONE_, ONE_),
    IN_("integrate_delta_time", BOOL), OUT_("result", VEC3))
SIG(MUL_Q, DEF_("initial", QUAT, QUAT_ID_), DEF_("multiplier", QUAT, QUAT_ID_), IN_("integrate_delta_time", BOOL),
    IN_("flip_order", BOOL), OUT_("result", QUAT))
SIG(MUL_T, DEF_("initial", TRANSFORM, XFORM_ID_), DEF_("multiplier", TRANSFORM, XFORM_ID_),
    IN_("integrate_delta_time", BOOL), IN_("flip_order", BOOL), OUT_("result", TRANSFORM))
SIG(LERP_F, IN_("initial", FLOAT), IN_("target", FLOAT), IN_("blend", FLOAT), IN_("integrate_delta_time", BOOL),
    OUT_("result", FLOAT))
SIG(LERP_V, IN_("initial", VEC3), IN_("target", VEC3), IN_("blend", FLOAT), IN_("integrate_delta_time", BOOL),
    OUT_("result", VEC3))
SIG(LERP_Q, DEF_("initial", QUAT, QUAT_ID_), DEF_("target", QUAT, QUAT_ID_), IN_("blend", FLOAT),
    IN_("integrate_delta_time", BOOL), OUT_("result", QUAT))
SIG(LERP_T, DEF_("initial", TRANSFORM, XFORM_ID_), DEF_("target", TRANSFORM, XFORM_ID_), IN_("blend", FLOAT),
    IN_("integrate_delta_time", BOOL), OUT_("result", TRANSFORM))
SIG(RANGE_F, IN_("value", FLOAT), OUT_("minimum", FLOAT), OUT_("maximum", FLOAT))
SIG(RANGE_V, IN_("value", VEC3), OUT_("minimum", VEC3), OUT_("maximum", VEC3))
SIG(DELTA_F, IN_("value", FLOAT), OUT_("delta", FLOAT), OUT_("previous", FLOAT))
SIG(DELTA_V, IN_("value", VEC3), OUT_("delta", VEC3), OUT_("previous", VEC3))
SIG(DELTA_Q, DEF_("value", QUAT, QUAT_ID_), OUT_("delta", QUAT), OUT_("previous", QUAT))
SIG(DELTA_T, DEF_("value", TRANSFORM, XFORM_ID_), OUT_("delta", TRANSFORM), OUT_("previous", TRANSFORM))
// Strength 64, damp 0.01, blend 5.
SIG(VERLET, IN_("target", VEC3), DEF_("strength", FLOAT, 0x42800000u), DEF_("damp", FLOAT, 0x3c23d70au),
    DEF_("blend", FLOAT, 0x40a00000u), IN_("force", VEC3), OUT_("position", VEC3), OUT_("velocity", VEC3),
    OUT_("acceleration", VEC3))
SIG(TIMELINE, DEF_("speed", FLOAT, ONE_), OUT_("time", FLOAT))
SIG(TIMELOOP, DEF_("speed", FLOAT, ONE_), DEF_("duration", FLOAT, ONE_), IN_("normalize", BOOL),
    OUT_("absolute", FLOAT), OUT_("relative", FLOAT), OUT_("flip_flop", FLOAT), OUT_("even", BOOL))

SIG(NOISE_F, IN_("value", FLOAT), DEF_("speed", FLOAT, 0x3dcccccdu), DEF_("frequency", FLOAT, ONE_),
    IN_("minimum", FLOAT), DEF_("maximum", FLOAT, ONE_), OUT_("result", FLOAT))
SIG(NOISE_V, IN_("value", VEC3), DEF_("speed", VEC3, 0x3dcccccdu, 0x3dcccccdu, 0x3dcccccdu),
    DEF_("frequency", VEC3, ONE_, ONE_, ONE_), IN_("minimum", FLOAT), DEF_("maximum", FLOAT, ONE_),
    OUT_("result", VEC3))

SIG(RAND_F, DEF_("seed", INT, 217u), IN_("minimum", FLOAT), DEF_("maximum", FLOAT, ONE_), IN_("duration", FLOAT),
    OUT_("result", FLOAT))
SIG(RAND_I, DEF_("seed", INT, 217u), IN_("minimum", INT), DEF_("maximum", INT, 1u), IN_("duration", FLOAT),
    OUT_("result", INT))
SIG(RAND_V, DEF_("seed", INT, 217u), IN_("minimum", FLOAT), DEF_("maximum", FLOAT, ONE_), IN_("duration", FLOAT),
    OUT_("result", VEC3))

SIG(ALPHA_F, IN_("value", FLOAT), IN_("map_range", BOOL), IN_("in_minimum", FLOAT), DEF_("in_maximum", FLOAT, ONE_),
    IN_("out_minimum", FLOAT), DEF_("out_maximum", FLOAT, ONE_), DEF_("scale", FLOAT, ONE_), IN_("bias", FLOAT),
    IN_("clamp_result", BOOL), IN_("clamp_minimum", FLOAT), DEF_("clamp_maximum", FLOAT, ONE_),
    IN_("interp_result", BOOL), DEF_("interp_speed_increasing", FLOAT, 0x41200000u),
    DEF_("interp_speed_decreasing", FLOAT, 0x41200000u), OUT_("result", FLOAT))

#define NODE(name, state, pins, fn)                                                                        \
    {name, "Simulation", AGES_RIGVM_NODE_STATEFUL, static_cast<uint32_t>(sizeof(state)), pins,             \
     static_cast<uint32_t>(sizeof(pins) / sizeof(pins[0])), fn}

const NodeDef kNodes[] = {
    NODE("sim.accumulate.add.float", Held<float>, ADD_F, add_float),
    NODE("sim.accumulate.add.vec3", Held<ages_vec3>, ADD_V, add_vec3),
    NODE("sim.accumulate.mul.float", Held<float>, MUL_F, mul_float),
    NODE("sim.accumulate.mul.vec3", Held<ages_vec3>, MUL_V, mul_vec3),
    NODE("sim.accumulate.mul.quat", Held<ages_quat>, MUL_Q, mul_quat),
    NODE("sim.accumulate.mul.transform", Held<ages_transform>, MUL_T, mul_transform),
    NODE("sim.accumulate.lerp.float", Held<float>, LERP_F, lerp_float),
    NODE("sim.accumulate.lerp.vec3", Held<ages_vec3>, LERP_V, lerp_vec3),
    NODE("sim.accumulate.lerp.quat", Held<ages_quat>, LERP_Q, lerp_quat),
    NODE("sim.accumulate.lerp.transform", Held<ages_transform>, LERP_T, lerp_transform),
    NODE("sim.accumulate.range.float", FloatRange, RANGE_F, range_float),
    NODE("sim.accumulate.range.vec3", VecRange, RANGE_V, range_vec3),
    NODE("sim.delta.float", Held<float>, DELTA_F, delta_float),
    NODE("sim.delta.vec3", Held<ages_vec3>, DELTA_V, delta_vec3),
    NODE("sim.delta.quat", Held<ages_quat>, DELTA_Q, delta_quat),
    NODE("sim.delta.transform", Held<ages_transform>, DELTA_T, delta_transform),
    NODE("sim.verlet.vec3", VerletState, VERLET, verlet_vec3),
    NODE("sim.timeline", Held<float>, TIMELINE, timeline),
    NODE("sim.time_loop", LoopState, TIMELOOP, time_loop),
    NODE("sim.noise.float", NoiseState, NOISE_F, noise_float),
    NODE("sim.noise.vec3", NoiseState, NOISE_V, noise_vec3),
    NODE("sim.alpha_interp.float", Held<float>, ALPHA_F, alpha_interp),
    NODE("sim.random.float", RandomState, RAND_F, random_float),
    NODE("sim.random.int", RandomState, RAND_I, random_int),
    NODE("sim.random.vec3", RandomState, RAND_V, random_vec3),
};

}  // namespace

NodeTable sim_nodes()
{
    return NodeTable{kNodes, static_cast<uint32_t>(sizeof(kNodes) / sizeof(kNodes[0]))};
}

}  // namespace rigvm
}  // namespace ages
