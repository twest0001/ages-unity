// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/Camera/{CameraShakeBase,CameraShakeSourceComponent,CameraAnimationHelper}.cpp,
//           Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp (PerlinNoise1D),
//           Engine/Plugins/Cameras/EngineCameras/Source/EngineCameras/Private/Shakes/{WaveOscillator,PerlinNoise}CameraShakePattern.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A shake is a list of oscillators on seven channels with one blend weight.
// A SHAKE node keeps a whole ages_camera_epic_shake in its 128-byte state; id 1
// marks it as started.

#include "ages/epic/ages_camera_epic.h"
#include "ages/core/rng.hpp"
#include "src/cam_math.h"

namespace dm = ages::dmath;
using ages::camera::clampf;

static_assert(sizeof(ages_camera_epic_shake) <= sizeof(ages_camera_epic_node_state), "shake state must fit a node");

namespace {

constexpr uint32_t kPlaying = 1u, kBlendingIn = 2u, kBlendingOut = 4u;
constexpr float kTwoPi = 2.0f * dm::kPi;
constexpr float kMaxPitch = 89.9f * ages::camera::kDegToRad;

const uint8_t kPermutation[512] = {
    63, 9, 212, 205, 31, 128, 72, 59, 137, 203, 195, 170, 181, 115, 165, 40,
    116, 139, 175, 225, 132, 99, 222, 2, 41, 15, 197, 93, 169, 90, 228, 43,
    221, 38, 206, 204, 73, 17, 97, 10, 96, 47, 32, 138, 136, 30, 219, 78,
    224, 13, 193, 88, 134, 211, 7, 112, 176, 19, 106, 83, 75, 217, 85, 0,
    98, 140, 229, 80, 118, 151, 117, 251, 103, 242, 81, 238, 172, 82, 110, 4,
    227, 77, 243, 46, 12, 189, 34, 188, 200, 161, 68, 76, 171, 194, 57, 48,
    247, 233, 51, 105, 5, 23, 42, 50, 216, 45, 239, 148, 249, 84, 70, 125,
    108, 241, 62, 66, 64, 240, 173, 185, 250, 49, 6, 37, 26, 21, 244, 60,
    223, 255, 16, 145, 27, 109, 58, 102, 142, 253, 120, 149, 160, 124, 156, 79,
    186, 135, 127, 14, 121, 22, 65, 54, 153, 91, 213, 174, 24, 252, 131, 192,
    190, 202, 208, 35, 94, 231, 56, 95, 183, 163, 111, 147, 25, 67, 36, 92,
    236, 71, 166, 1, 187, 100, 130, 143, 237, 178, 158, 104, 184, 159, 177, 52,
    214, 230, 119, 87, 114, 201, 179, 198, 3, 248, 182, 39, 11, 152, 196, 113,
    20, 232, 69, 141, 207, 234, 53, 86, 180, 226, 74, 150, 218, 29, 133, 8,
    44, 123, 28, 146, 89, 101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129,
    33, 18, 209, 61, 191, 199, 157, 245, 55, 164, 167, 215, 246, 144, 107, 235,
    63, 9, 212, 205, 31, 128, 72, 59, 137, 203, 195, 170, 181, 115, 165, 40,
    116, 139, 175, 225, 132, 99, 222, 2, 41, 15, 197, 93, 169, 90, 228, 43,
    221, 38, 206, 204, 73, 17, 97, 10, 96, 47, 32, 138, 136, 30, 219, 78,
    224, 13, 193, 88, 134, 211, 7, 112, 176, 19, 106, 83, 75, 217, 85, 0,
    98, 140, 229, 80, 118, 151, 117, 251, 103, 242, 81, 238, 172, 82, 110, 4,
    227, 77, 243, 46, 12, 189, 34, 188, 200, 161, 68, 76, 171, 194, 57, 48,
    247, 233, 51, 105, 5, 23, 42, 50, 216, 45, 239, 148, 249, 84, 70, 125,
    108, 241, 62, 66, 64, 240, 173, 185, 250, 49, 6, 37, 26, 21, 244, 60,
    223, 255, 16, 145, 27, 109, 58, 102, 142, 253, 120, 149, 160, 124, 156, 79,
    186, 135, 127, 14, 121, 22, 65, 54, 153, 91, 213, 174, 24, 252, 131, 192,
    190, 202, 208, 35, 94, 231, 56, 95, 183, 163, 111, 147, 25, 67, 36, 92,
    236, 71, 166, 1, 187, 100, 130, 143, 237, 178, 158, 104, 184, 159, 177, 52,
    214, 230, 119, 87, 114, 201, 179, 198, 3, 248, 182, 39, 11, 152, 196, 113,
    20, 232, 69, 141, 207, 234, 53, 86, 180, 226, 74, 150, 218, 29, 133, 8,
    44, 123, 28, 146, 89, 101, 154, 220, 126, 155, 122, 210, 168, 254, 162, 129,
    33, 18, 209, 61, 191, 199, 157, 245, 55, 164, 167, 215, 246, 144, 107, 235,
};

float grad1(uint32_t hash, float x)
{
    static const float scales[16] = {-1.0f, -0.875f, -0.75f, -0.625f, -0.5f, -0.375f, -0.25f, -0.125f,
                                     0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, 1.0f};
    return scales[hash & 15] * x;
}

// FCameraShakeState::Update. Returns the blend weight; clears kPlaying at the end.
float update_weight(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc, float dt)
{
    float weight = 1.0f;
    s->elapsed += dt;
    if (s->flags & kBlendingIn) s->blend_in_time += dt;
    if (s->flags & kBlendingOut) s->blend_out_time += dt;

    if (s->duration > 0.0f) {
        if (s->elapsed < 0.0f || s->elapsed >= s->duration) {
            s->flags &= ~kPlaying;
            return 0.0f;
        }
        const float remaining = s->duration - s->elapsed;
        if (desc->blend_out > 0.0f && !(s->flags & kBlendingOut) && remaining < desc->blend_out) {
            s->flags |= kBlendingOut;
            s->blend_out_time = desc->blend_out - remaining;
        }
    }
    if (desc->blend_in > 0.0f && (s->flags & kBlendingIn)) {
        if (s->blend_in_time < desc->blend_in) {
            weight *= s->blend_in_time / desc->blend_in;
        } else {
            s->flags &= ~kBlendingIn;
            s->blend_in_time = desc->blend_in;
        }
    }
    if (desc->blend_out > 0.0f && (s->flags & kBlendingOut)) {
        if (s->blend_out_time < desc->blend_out) {
            weight *= 1.0f - s->blend_out_time / desc->blend_out;
        } else {  // also the only end of an infinite shake
            s->flags &= ~(kBlendingOut | kPlaying);
            s->blend_out_time = desc->blend_out;
            return 0.0f;
        }
    }
    return weight;
}

}  // namespace

extern "C" float ages_camera_epic_perlin1(float x)
{
    if (!(__builtin_fabsf(x) < 16777216.0f)) return 0.0f;  // no lattice left in a float (and NaN)
    const float floor = __builtin_floorf(x);
    const uint32_t xi = uint32_t(int32_t(floor)) & 255u;
    x -= floor;
    const float u = x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
    const float a = grad1(kPermutation[xi], x);
    const float b = grad1(kPermutation[xi + 1], x - 1.0f);
    return 2.0f * ages::camera::lerpf(a, b, u);
}

extern "C" void ages_camera_epic_shake_start(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc,
                                             const ages_camera_oscillator* oscillators, float duration_override, uint32_t seed)
{
    s->flags = kPlaying | (desc->blend_in > 0.0f ? kBlendingIn : 0u);
    s->duration = duration_override > 0.0f ? duration_override : desc->duration;
    s->elapsed = s->blend_in_time = s->blend_out_time = 0.0f;
    ages::Rng rng(seed);
    for (uint32_t i = 0; i < AGES_CAMERA_MAX_OSCILLATORS; ++i) {
        s->offsets[i] = 0.0f;
        if (i >= desc->oscillator_count) continue;
        const ages_camera_oscillator& o = oscillators[desc->first_oscillator + i];
        if (o.initial_offset != AGES_CAMERA_OSC_START_RANDOM) continue;
        s->offsets[i] = o.kind == AGES_CAMERA_OSC_PERLIN ? float(rng.next_below(255)) : rng.next_float() * kTwoPi;
    }
}

extern "C" void ages_camera_epic_shake_stop(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc, uint32_t immediately)
{
    if (immediately || !(desc->blend_out > 0.0f)) {
        s->flags &= ~kPlaying;
    } else if (!(s->flags & kBlendingOut)) {
        s->flags |= kBlendingOut;
        s->blend_out_time = 0.0f;
    }
}

extern "C" uint32_t ages_camera_epic_shake_update(ages_camera_epic_shake* s, const ages_camera_shake_desc* desc,
                                                  const ages_camera_oscillator* oscillators, float dt,
                                                  ages_camera_epic_shake_delta* out)
{
    for (float& c : out->channel) c = 0.0f;
    if (!(s->flags & kPlaying)) return 0;
    const float weight = update_weight(s, desc, dt);
    if (!(s->flags & kPlaying)) return 0;

    uint32_t count = desc->oscillator_count;
    if (count > AGES_CAMERA_MAX_OSCILLATORS) count = AGES_CAMERA_MAX_OSCILLATORS;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_camera_oscillator& o = oscillators[desc->first_oscillator + i];
        if (o.amplitude == 0.0f || uint32_t(o.channel) >= AGES_CAMERA_CHANNEL_COUNT) continue;
        float value;
        if (o.kind == AGES_CAMERA_OSC_PERLIN) {
            s->offsets[i] += dt * o.frequency;
            value = o.amplitude * ages_camera_epic_perlin1(s->offsets[i]);
        } else {
            s->offsets[i] += dt * o.frequency * kTwoPi;
            value = o.amplitude * dm::sin(s->offsets[i]);
        }
        out->channel[o.channel] += value * weight;
    }
    return 1;
}

extern "C" void ages_camera_epic_shake_apply(const ages_space* space, const ages_camera_epic_shake_delta* delta, float scale,
                                             int32_t play_space, ages_vec3 user_rotation, ages_camera_pose* pose)
{
    const float* c = delta->channel;
    ages_quat frame = dm::quat_identity();
    if (play_space == AGES_CAMERA_PLAY_CAMERA_LOCAL) frame = pose->rotation;
    else if (play_space == AGES_CAMERA_PLAY_USER) frame = ages_camera_epic_quat_from_rotation(space, user_rotation);

    const ages_vec3 offset = {c[AGES_CAMERA_CHANNEL_RIGHT] * scale, c[AGES_CAMERA_CHANNEL_UP] * scale,
                              c[AGES_CAMERA_CHANNEL_FORWARD] * scale};
    pose->position = dm::add(pose->position, ages_camera_epic_to_host(space, frame, offset));
    pose->fov_y += c[AGES_CAMERA_CHANNEL_FOV] * scale;

    const ages_vec3 angles = {c[AGES_CAMERA_CHANNEL_YAW] * scale, c[AGES_CAMERA_CHANNEL_PITCH] * scale,
                              c[AGES_CAMERA_CHANNEL_ROLL] * scale};
    if (angles.x == 0.0f && angles.y == 0.0f && angles.z == 0.0f) return;
    const ages_quat d = ages_camera_epic_quat_from_rotation(space, angles);
    ages_quat q = play_space == AGES_CAMERA_PLAY_CAMERA_LOCAL
                      ? dm::quat_mul(pose->rotation, d)
                      : dm::quat_mul(dm::quat_mul(frame, dm::quat_mul(d, dm::quat_conjugate(frame))), pose->rotation);
    ages_vec3 r = ages_camera_epic_rotation_from_quat(space, dm::quat_normalize(q));
    if (r.y > kMaxPitch || r.y < -kMaxPitch) {
        r.y = clampf(r.y, -kMaxPitch, kMaxPitch);
        q = ages_camera_epic_quat_from_rotation(space, r);
    }
    pose->rotation = dm::quat_normalize(q);
}

// UCameraShakeSourceComponent::GetAttenuationFactor.
extern "C" float ages_camera_epic_attenuation(float distance, float inner_radius, float outer_radius, int32_t attenuation)
{
    if (inner_radius < outer_radius) {
        const float f = 1.0f - clampf((distance - inner_radius) / (outer_radius - inner_radius), 0.0f, 1.0f);
        return attenuation == AGES_CAMERA_ATTENUATION_QUADRATIC ? f * f : f;
    }
    if (outer_radius > 0.0f) return distance < outer_radius ? 1.0f : 0.0f;
    return 1.0f;
}

extern "C" void ages_camera_epic_run_shake_node(const ages_camera_node* node, ages_camera_epic_node_context* nc,
                                                ages_camera_epic_node_state* state, ages_camera_pose* pose)
{
    if (!nc->set) return;
    const uint32_t name = uint32_t(node->i[0]);
    const ages_camera_shake_desc* desc = nullptr;
    for (uint32_t i = 0; i < nc->set->shake_count; ++i)
        if (nc->set->shakes[i].name == name) desc = &nc->set->shakes[i];
    if (!desc) return;

    ages_camera_epic_shake s;
    __builtin_memcpy(&s, state, sizeof(s));
    if (s.id != 1 || s.shake != name) {
        s = ages_camera_epic_shake{};
        s.id = 1;
        s.shake = name;
        ages_camera_epic_shake_start(&s, desc, nc->set->oscillators, 0.0f, nc->rng_seed);
    }
    ages_camera_epic_shake_delta delta;
    if (ages_camera_epic_shake_update(&s, desc, nc->set->oscillators, nc->dt, &delta))
        ages_camera_epic_shake_apply(nc->space, &delta, node->p[0], desc->play_space, ages_vec3{0.0f, 0.0f, 0.0f}, pose);
    __builtin_memcpy(state, &s, sizeof(s));
}
