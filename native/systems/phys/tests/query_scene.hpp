// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A self-contained scene for the query and character-provider tests: bodies with
// primitive shapes behind a real SpatialPartition, exposed as a QueryScene. Also
// the test host (the character provider asks for 64-byte alignment).
#ifndef AGES_PHYS_TESTS_QUERY_SCENE_HPP
#define AGES_PHYS_TESTS_QUERY_SCENE_HPP

#include <vector>

#include "core_common.hpp"

#include "ages/phys/spatial.hpp"
#include "src/query.hpp"

namespace test {

using namespace ages::phys;

struct Host {
    ages_space space = {};
    ages_host_api api = {};

    Host()
    {
        space.size = sizeof(space);
        space.version = AGES_SPACE_VERSION;
        space.up = ages_vec3{0, 1, 0};
        space.forward = ages_vec3{0, 0, 1};
        space.right = ages_vec3{1, 0, 0};
        space.handedness = AGES_HANDED_LEFT;
        space.meters_per_unit = 1.0f;
        api.size = sizeof(api);
        api.version = AGES_HOST_API_VERSION;
        api.space = &space;
        api.mem_alloc = alloc;
        api.mem_free = release;
    }
    static void* AGES_CALL alloc(void*, uint64_t size, uint64_t align, uint32_t)
    {
        if (align < 16) align = 16;
#if defined(_WIN32)
        return _aligned_malloc(size_t(size), size_t(align));
#else
        return aligned_alloc(size_t(align), size_t((size + align - 1) / align * align));
#endif
    }
    static void AGES_CALL release(void*, void* p)
    {
#if defined(_WIN32)
        _aligned_free(p);
#else
        free(p);
#endif
    }
};

struct ShapeSpec {
    GeomRef geom;                  // internal units
    Vec3 local_pos;
    Rotation3 local_rot;
    uint64_t block_mask = 1, overlap_mask = 0;
    uint32_t channel = 0, mask_filter = 0;
    uint32_t flags = AGES_PHYS_SHAPE_QUERY;
    uint64_t user = 0;
    float walkable_slope_cos = 0;
    uint32_t surface = 0;
};

struct BodySpec {
    bool alive = false;
    bool disabled = false;
    int32_t type = AGES_PHYS_BODY_STATIC;
    uint64_t user = 0;
    Vec3 pos;
    Rotation3 rot;
    std::vector<ShapeSpec> shapes;
    SpatialHandle handle;
};

struct Scene {
    Host host;
    SpatialPartition partition;
    std::vector<BodySpec> bodies;
    QueryScene scene = {};

    explicit Scene(uint32_t capacity, const ages_space* space = nullptr) : bodies(capacity)
    {
        if (space) host.space = *space;
        SpatialPartitionConfig config;
        if (!partition.init(&host.api, config)) abort();
        scene.partition = &partition;
        scene.user = this;
        scene.units = Units::from_space(host.space);
        scene.space = &host.space;
        scene.shape_count = shape_count;
        scene.shape = shape;
        scene.convex = convex;
        scene.surface = surface;
    }
    ~Scene() { partition.shutdown(); }
    Scene(const Scene&) = delete;

    RigidTransform3 world_tm(const BodySpec& b, const ShapeSpec& s) const
    {
        RigidTransform3 local, actor;
        local.translation = s.local_pos;
        local.rotation = s.local_rot;
        actor.translation = b.pos;
        actor.rotation = b.rot;
        return local * actor;
    }

    AABB3 bounds_of(const BodySpec& b) const
    {
        AABB3 box = AABB3::empty_aabb();
        for (const ShapeSpec& s : b.shapes) box.grow_to_include(geom_world_bounds(s.geom, world_tm(b, s)));
        return box;
    }

    // Replace a body, keeping its partition entry.
    void put(uint32_t slot, const BodySpec& spec)
    {
        const SpatialHandle handle = bodies[slot].handle;
        bodies[slot] = spec;
        bodies[slot].handle = handle;
        sync(slot);
    }

    // Call after filling or moving bodies[slot].
    void sync(uint32_t slot)
    {
        BodySpec& b = bodies[slot];
        const SpatialCategory category =
            b.type == AGES_PHYS_BODY_STATIC ? SpatialCategory::Static : SpatialCategory::Dynamic;
        if (!b.alive) {
            if (b.handle.index != 0xFFFFFFFFu) partition.remove(b.handle);
            b.handle = SpatialHandle();
        } else if (b.handle.index == 0xFFFFFFFFu) {
            partition.insert(slot, bounds_of(b), category, b.handle);
        } else {
            partition.update(slot, bounds_of(b), category, b.handle);
        }
    }

    static const Scene& self(const void* user) { return *static_cast<const Scene*>(user); }

    static uint32_t shape_count(const void* user, uint64_t slot)
    {
        const BodySpec& b = self(user).bodies[size_t(slot)];
        return b.disabled ? 0 : uint32_t(b.shapes.size());
    }

    static bool shape(const void* user, uint64_t slot, uint32_t index, QueryShape& out)
    {
        const Scene& sc = self(user);
        const BodySpec& b = sc.bodies[size_t(slot)];
        const ShapeSpec& s = b.shapes[index];
        if (!(s.flags & AGES_PHYS_SHAPE_QUERY)) return false;
        out.geom = s.geom;
        out.world_tm = sc.world_tm(b, s);
        out.block_mask = s.block_mask;
        out.overlap_mask = s.overlap_mask;
        out.channel = s.channel;
        out.mask_filter = s.mask_filter;
        out.flags = s.flags;
        out.shape_index = index;
        out.body.id = slot + 1;
        out.shape_user = s.user;
        out.body_user = b.user;
        out.body_type = b.type;
        out.walkable_slope_cos = s.walkable_slope_cos;
        out.body_has_complex = false;
        for (const ShapeSpec& other : b.shapes) out.body_has_complex |= (other.flags & AGES_PHYS_SHAPE_COMPLEX) != 0;
        return true;
    }

    static bool convex(const void*, uint64_t, GeomRef&) { return false; }

    static uint32_t surface(const void* user, uint64_t slot, uint32_t shape_index, int32_t)
    {
        return self(user).bodies[size_t(slot)].shapes[shape_index].surface;
    }
};

// A random sphere, box or capsule, sizes in cm.
inline GeomRef random_geom(Rng& rng, Real lo, Real hi)
{
    GeomRef g = {};
    switch (rng.below(3)) {
    case 0:
        query_geom_sphere(rng.range(lo, hi), g);
        break;
    case 1: {
        const Vec3 half = rng.vec(lo, hi);
        query_geom_box(half, rng.below(2) ? 0 : lo * Real(0.1), g);
        break;
    }
    default: {
        const Vec3 axis = rng.direction() * rng.range(lo, hi);
        query_geom_capsule(-axis, axis, rng.range(lo, hi), g);
        break;
    }
    }
    return g;
}

}  // namespace test

#endif
