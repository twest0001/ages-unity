// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Shared by the ages_motion tests that go through the C ABI.
#ifndef AGES_MOTION_TEST_HPP
#define AGES_MOTION_TEST_HPP

#include <string.h>

#include "ages/ages_motion.h"
#include "ages/epic/ages_motion_defs.h"
#include "ages/animcore/skeleton.hpp"
#include "ages/core/array.hpp"
#include "ages/core/dmath.hpp"
#include "tests/test_support.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace motiontest {

struct Bytes {
    ages::Array<uint8_t> data;
    explicit Bytes(ages::Host host) : data(host) {}
    static ages_result AGES_CALL write(void* user, const void* src, uint64_t size)
    {
        Bytes* b = static_cast<Bytes*>(user);
        return b->data.append(static_cast<const uint8_t*>(src), uint32_t(size)) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }
    ages_writer writer() { return ages_writer{this, write}; }
};

// The host spaces of DESIGN section 8. Index 1 (Y-up, left-handed, metres) is
// the one the test data is written in.
struct SpaceDef {
    const char* name;
    ages_vec3 right, up, forward;
    int32_t handedness;
    float meters_per_unit;
};
inline const SpaceDef kSpaces[3] = {
    {"z-up-left-cm", {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, AGES_HANDED_LEFT, 0.01f},
    {"y-up-left-m", {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, AGES_HANDED_LEFT, 1.0f},
    {"y-up-right-m", {1, 0, 0}, {0, 1, 0}, {0, 0, -1}, AGES_HANDED_RIGHT, 1.0f},
};

// Maps data written as (right, up, forward) metres into a host space and back.
struct Basis {
    SpaceDef def;
    float det() const { return ages::dmath::dot(def.right, ages::dmath::cross(def.up, def.forward)); }
    ages_vec3 dir(ages_vec3 v) const
    {
        using namespace ages::dmath;
        return add(add(scale(def.right, v.x), scale(def.up, v.y)), scale(def.forward, v.z));
    }
    ages_vec3 point(ages_vec3 v) const { return ages::dmath::scale(dir(v), 1.0f / def.meters_per_unit); }
    ages_vec3 scales(ages_vec3 s) const
    {
        const ages_vec3 d = dir(s);
        return ages_vec3{__builtin_fabsf(d.x), __builtin_fabsf(d.y), __builtin_fabsf(d.z)};
    }
    ages_quat rot(ages_quat q) const
    {
        const ages_vec3 v = ages::dmath::scale(dir(ages_vec3{q.x, q.y, q.z}), det());
        return ages_quat{v.x, v.y, v.z, q.w};
    }
    ages_transform transform(const ages_transform& t) const
    {
        ages_transform out = {};
        out.rot = rot(t.rot);
        out.pos = point(t.pos);
        out.scale = scales(t.scale);
        return out;
    }
};

// A loaded library over a counting host.
struct Library {
    TestHost host;
    const ages_plugin_desc* desc = nullptr;
    const ages_motion_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;

    explicit Library(const SpaceDef& space = kSpaces[1])
    {
        host.space.up = space.up;
        host.space.forward = space.forward;
        host.space.right = space.right;
        host.space.handedness = space.handedness;
        host.space.meters_per_unit = space.meters_per_unit;
        host.api.worker_count = [](void*) -> uint32_t { return 1u; };
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_motion_api*>(desc->api);
        CHECK(desc->init(&host.api, &ctx) == AGES_OK);
    }
    ~Library()
    {
        desc->shutdown(ctx);
        CHECK(host.live == 0);
    }
};

// Registers a chain-like skeleton of `bones` bones (parent = (i-1)/2) under `id`.
inline void register_skeleton(Library& lib, ages_asset_id id, uint32_t bones)
{
    const ages::Host host(&lib.host.api);
    ages::Array<int32_t> parents(host);
    ages::Array<ages_transform> ref(host);
    ages::Array<char> text(host);
    ages::Array<const char*> names(host);
    CHECK(parents.resize(bones) && ref.resize(bones) && text.resize(bones * 16) && names.resize(bones));
    for (uint32_t i = 0; i < bones; ++i) {
        parents[i] = i ? int32_t((i - 1) / 2) : -1;
        ref[i].rot = ages::dmath::quat_identity();
        ref[i].pos = ages_vec3{0.0f, 0.1f, 0.0f};
        ref[i].scale = ages_vec3{1.0f, 1.0f, 1.0f};
        snprintf(&text[i * 16], 16, "b%u", i);
        names[i] = &text[i * 16];
    }
    ages_skeleton_desc d = {};
    d.size = sizeof d;
    d.version = AGES_SKELETON_DESC_VERSION;
    d.bone_count = bones;
    d.parents = parents.data();
    d.names = names.data();
    d.ref_local = ref.data();
    Bytes blob(host);
    const ages_writer w = blob.writer();
    CHECK(ages::anim::skeleton_encode(host, d, &w) == AGES_OK);
    CHECK(lib.api->asset_register(lib.ctx, id, blob.data.data(), blob.data.size(), AGES_ASSET_REG_COPY) == AGES_OK);
}

}  // namespace motiontest


// Inertializer settings with this method; zero fields take the 5.9 defaults.
inline ages_inertializer_settings inertial_settings(int32_t method)
{
    ages_inertializer_settings s = {};
    s.size = sizeof s;
    s.version = AGES_INERTIALIZER_SETTINGS_VERSION;
    s.method = method;
    return s;
}

#endif
