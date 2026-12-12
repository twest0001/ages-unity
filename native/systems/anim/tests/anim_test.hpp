// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared helpers for the anim tests: a host, writers and a procedural skeleton.
#ifndef AGES_ANIM_TEST_HPP
#define AGES_ANIM_TEST_HPP

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ages/animcore/clip.hpp"
#include "ages/animcore/pose.hpp"
#include "ages/animcore/skeleton.hpp"
#include "ages/animcore/space.hpp"
#include "tests/test_support.hpp"

namespace anim_test {

using namespace ages::anim;
namespace dmath = ages::dmath;

#define CHECK_NEAR(a, b, eps)                                                                              \
    do {                                                                                                   \
        const float va = float(a), vb = float(b);                                                          \
        if (!(fabsf(va - vb) <= float(eps))) {                                                             \
            fprintf(stderr, "%s:%d: FAIL: %s = %g, %s = %g\n", __FILE__, __LINE__, #a, double(va), #b,     \
                    double(vb));                                                                           \
            exit(1);                                                                                       \
        }                                                                                                  \
    } while (0)

// TestHost with any power-of-two alignment (ACL asks for more than 16).
struct AnimHost : TestHost {
    AnimHost()
    {
        api.mem_alloc = aligned_alloc_fn;
        api.mem_free = aligned_free_fn;
    }
    static void* AGES_CALL aligned_alloc_fn(void* user, uint64_t size, uint64_t align, uint32_t)
    {
        if (align < sizeof(void*)) align = sizeof(void*);
        void* raw = malloc(static_cast<size_t>(size + align + sizeof(void*)));
        if (!raw) return nullptr;
        const uintptr_t at = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + align - 1) & ~uintptr_t(align - 1);
        reinterpret_cast<void**>(at)[-1] = raw;
        ++static_cast<AnimHost*>(static_cast<TestHost*>(user))->live;
        ++static_cast<AnimHost*>(static_cast<TestHost*>(user))->allocs;
        return reinterpret_cast<void*>(at);
    }
    static void AGES_CALL aligned_free_fn(void* user, void* ptr)
    {
        if (!ptr) return;
        --static_cast<AnimHost*>(static_cast<TestHost*>(user))->live;
        free(static_cast<void**>(ptr)[-1]);
    }
};

// A blob in 16-byte aligned memory, filled through an ages_writer.
struct Blob {
    uint8_t* data = nullptr;
    uint64_t size = 0;
    Blob() = default;
    Blob(const Blob&) = delete;
    ~Blob() { free(data); }
    static ages_result AGES_CALL write_fn(void* user, const void* bytes, uint64_t n)
    {
        Blob* b = static_cast<Blob*>(user);
        free(b->data);
        b->data = static_cast<uint8_t*>(malloc(n));  // 16-byte aligned on 64-bit targets
        memcpy(b->data, bytes, n);
        b->size = n;
        return AGES_OK;
    }
    ages_writer writer() { return ages_writer{this, write_fn}; }
};

inline ages_space space_z_up_lh_cm()
{
    ages_space s = {};
    s.size = sizeof s;
    s.version = AGES_SPACE_VERSION;
    s.up = {0, 0, 1};
    s.forward = {1, 0, 0};
    s.right = {0, 1, 0};
    s.handedness = AGES_HANDED_LEFT;
    s.meters_per_unit = 0.01f;
    return s;
}
inline ages_space space_y_up_lh_m()
{
    ages_space s = space_z_up_lh_cm();
    s.up = {0, 1, 0};
    s.forward = {0, 0, 1};
    s.right = {1, 0, 0};
    s.meters_per_unit = 1.0f;
    return s;
}
inline ages_space space_y_up_rh_m()
{
    ages_space s = space_y_up_lh_m();
    s.forward = {0, 0, -1};
    s.handedness = AGES_HANDED_RIGHT;
    return s;
}

// A tree of `bones` bones with deterministic, non-trivial local transforms.
struct ProceduralSkeleton {
    static constexpr uint32_t kMax = 256;
    uint32_t count = 0;
    int32_t parents[kMax];
    char names[kMax][16];
    const char* name_ptrs[kMax];
    ages_transform local[kMax];

    explicit ProceduralSkeleton(uint32_t bones, float unit = 1.0f)
    {
        count = bones;
        for (uint32_t i = 0; i < bones; ++i) {
            parents[i] = i == 0 ? -1 : int32_t((i - 1) / 2);
            snprintf(names[i], sizeof names[i], "bone_%u", i);
            name_ptrs[i] = names[i];
            const float f = float(i);
            const ages_quat q = euler_bone_local(0.07f * f, 0.11f * f, -0.05f * f);
            local[i] = Transform(q, ages_vec3{0.1f * unit, 0.02f * unit * float(i % 3), 0.2f * unit}).to_ages();
        }
        local[0] = Transform().to_ages();
    }
    ages_skeleton_desc desc() const
    {
        ages_skeleton_desc d = {};
        d.size = sizeof d;
        d.version = AGES_SKELETON_DESC_VERSION;
        d.bone_count = count;
        d.parents = parents;
        d.names = const_cast<const char**>(name_ptrs);
        d.ref_local = local;
        return d;
    }
};

// A walk-like cycle over a ProceduralSkeleton: sine joint rotations that loop,
// and a root that walks along `forward`, bobs along `up` and turns about `up`.
struct ProceduralClip {
    uint32_t frames, bones;
    float rate;
    ages_transform* data;
    float* curves;
    const char* curve_names[2] = {"phase", "speed"};

    ProceduralClip(const ProceduralSkeleton& s, uint32_t frame_count, float sample_rate, const Space& space,
                   float swing = 0.5f, float walk = 120.0f, float turn = 0.0f)
        : frames(frame_count), bones(s.count), rate(sample_rate)
    {
        data = static_cast<ages_transform*>(malloc(sizeof(ages_transform) * frames * bones));
        curves = static_cast<float*>(malloc(sizeof(float) * frames * 2));
        for (uint32_t f = 0; f < frames; ++f) {
            const float u = frames > 1 ? float(f) / float(frames - 1) : 0.0f;
            const float phase = u * kTwoPi;
            curves[f * 2] = u;
            curves[f * 2 + 1] = 1.0f + 0.5f * dmath::sin(phase);
            for (uint32_t b = 0; b < bones; ++b) {
                Transform t = Transform::from(s.local[b]);
                const float a = swing * dmath::sin(phase * float(1 + b % 2) + float(b) * 0.7f);
                t.q = quat_normalize(t.q * euler_bone_local(a, a * 0.3f, a * 0.1f));
                if (b == 0) {
                    t.t = space.forward() * (space.cm(walk) * u) + space.up() * (space.cm(3.0f) * dmath::sin(2 * phase));
                    t.q = space.heading_rotation(turn * u);
                }
                data[f * bones + b] = t.to_ages();
            }
        }
    }
    ProceduralClip(const ProceduralClip&) = delete;
    ~ProceduralClip()
    {
        free(data);
        free(curves);
    }
    ages_clip_desc desc() const
    {
        ages_clip_desc d = {};
        d.size = sizeof d;
        d.version = AGES_CLIP_DESC_VERSION;
        d.frame_count = frames;
        d.track_count = bones;
        d.sample_rate = rate;
        d.flags = AGES_CLIP_LOOPING;
        d.frames = data;
        d.curve_count = 2;
        d.curve_names = const_cast<const char**>(curve_names);
        d.curve_values = curves;
        d.root_motion_bone = 0;
        d.root_motion_mode = AGES_ROOT_MOTION_EXTRACT;
        d.compression = AGES_CLIP_COMPRESS_ACL;
        return d;
    }
};

inline ages_clip_event make_event(int32_t kind, float start, float end, const char* name)
{
    ages_clip_event e = {};
    e.start_time = start;
    e.end_time = end;
    e.kind = kind;
    e.name_id = ages_name_id(name);
    return e;
}

}  // namespace anim_test

#endif
