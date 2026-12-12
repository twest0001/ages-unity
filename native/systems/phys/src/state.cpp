// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State save and load (docs/systems/phys/DESIGN.md section 7): chunks PWLD, PBDY,
// PJNT, PIGN, PCOL and PEVT, each holding every world in id order. There is no
// PISL: islands are rebuilt from the contact and joint graph every substep, and
// the sleep counters are saved with the bodies.
#include <stddef.h>
#include <string.h>

#include "joints_api.hpp"
#include "query.hpp"
#include "solver_api.hpp"
#include "state.hpp"

namespace ages {
namespace phys {

void context_clear_worlds(Context& ctx)
{
    while (ctx.world_pool.size()) {
        const uint64_t id = ctx.world_pool.id_at(ctx.world_pool.size() - 1);
        World* world = ctx.worlds[HandlePool::index(id)];
        if (world) {
            if (ctx.char_queries) char_query_world_destroyed(*ctx.char_queries, *world);
            world_delete(world);
            ctx.worlds[HandlePool::index(id)] = nullptr;
        }
        ctx.world_pool.free(id);
    }
}

namespace {

constexpr uint32_t kWorldTag = AGES_FOURCC('P', 'W', 'L', 'D');
constexpr uint32_t kBodyTag = AGES_FOURCC('P', 'B', 'D', 'Y');
constexpr uint32_t kJointTag = AGES_FOURCC('P', 'J', 'N', 'T');
constexpr uint32_t kIgnoreTag = AGES_FOURCC('P', 'I', 'G', 'N');
constexpr uint32_t kContactTag = AGES_FOURCC('P', 'C', 'O', 'L');
constexpr uint32_t kEventTag = AGES_FOURCC('P', 'E', 'V', 'T');
constexpr uint32_t kChunkVersion = 1;
constexpr uint32_t kMaxFaceMaterials = 65536;

static_assert(sizeof(ShapeDef) == 216, "saved raw: no implicit padding");
static_assert(sizeof(BodyMotion) % sizeof(Real) == 0, "all reals");
static_assert(sizeof(WorldConfig) == 72, "saved raw: no implicit padding");

World* world_at(const Context& ctx, uint32_t i)
{
    return ctx.worlds[ctx.world_pool.index_at(i)];
}

// ---- save -------------------------------------------------------------------------
bool save_bodies(const World& world, BlobWriter& w)
{
    if (!world.bodies.save(w)) return false;
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        const BodyConfig& c = world.body_config[slot];
        if (!(w.put(c.user) && w.put(c.type) && w.put(c.flags) && w.put(c.collision_group) && w.put(c.shape_count) &&
              w.put(c.mass_override) && w.put(c.inertia_override) && w.put(c.inertia_rotation_override) &&
              w.put(c.com_override) && w.put(c.linear_damping) && w.put(c.angular_damping) &&
              w.put(c.max_linear_speed) && w.put(c.max_angular_speed) && w.put(c.sleep_threshold_scale)))
            return false;
        for (uint32_t s = 0; s < c.shape_count; ++s) {
            const Shape& shape = c.shapes[s];
            if (!(w.put(shape.def) &&
                  w.write(shape.face_materials, uint64_t(shape.def.face_material_count) * sizeof(uint64_t))))
                return false;
        }
        const BodyMass& m = world.body_mass[slot];
        if (!(w.put(m) && w.put(world.body_motion[slot]) && w.put(world.body_status[slot]) &&
              w.put(world.body_bounds[slot])))
            return false;
    }
    return true;
}

bool save_events(const World& world, BlobWriter& w)
{
    const uint32_t count = world.events.size() - world.event_head, zero = 0;
    return w.put(count) && w.put(zero) &&
           w.write(count ? world.events.data() + world.event_head : nullptr,
                   uint64_t(count) * sizeof(ages_phys_event)) &&
           collision_save_touching(world, w);
}

// One chunk holding `fn(world)` for every world, each after its id.
template <class F>
bool save_chunk(const Context& ctx, BlobWriter& w, uint32_t tag, uint32_t flags, F fn)
{
    if (!w.begin_chunk(tag, kChunkVersion, flags)) return false;
    for (uint32_t i = 0; i < ctx.world_pool.size(); ++i) {
        const World& world = *world_at(ctx, i);
        if (!(w.put(world.id) && fn(world))) return false;
    }
    return w.end_chunk();
}

// ---- load -------------------------------------------------------------------------
bool finite_reals(const void* data, uint64_t bytes)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t at = 0; at + sizeof(Real) <= bytes; at += sizeof(Real)) {
        Real v;
        memcpy(&v, p + at, sizeof(v));
        if (!(v - v == 0)) return false;
    }
    return true;
}

#define TRY(expr)                              \
    do {                                       \
        const ages_result r_ = (expr);         \
        if (r_ != AGES_OK) return r_;          \
    } while (0)

ages_result load_shape(Context& ctx, Shape& shape, int32_t body_type, BlobReader& in)
{
    TRY(in.get(&shape.def));
    const ShapeDef& d = shape.def;
    if (d.kind < AGES_PHYS_GEOM_SPHERE || d.kind > AGES_PHYS_GEOM_HEIGHTFIELD ||
        d.face_material_count > kMaxFaceMaterials || d.filter.channel >= AGES_PHYS_MAX_CHANNELS ||
        uint64_t(d.face_material_count) * sizeof(uint64_t) > in.remaining() ||
        // local transform, scale, points, radius, margin and slope are one run of reals
        !finite_reals(&d, offsetof(ShapeDef, geometry_id)) ||
        (body_type == AGES_PHYS_BODY_DYNAMIC &&
         (d.kind == AGES_PHYS_GEOM_MESH || d.kind == AGES_PHYS_GEOM_HEIGHTFIELD)))
        return AGES_ERR_CORRUPT_DATA;
    if (d.face_material_count) {
        shape.face_materials = ctx.host.alloc<uint64_t>(d.face_material_count, AGES_MEM_STATE);
        if (!shape.face_materials) return AGES_ERR_OUT_OF_MEMORY;
        TRY(in.read(shape.face_materials, uint64_t(d.face_material_count) * sizeof(uint64_t)));
    }
    // The host registers geometry before it loads state.
    return shape_derive(ctx, shape);
}

ages_result load_bodies(World& world, BlobReader& in)
{
    Context& ctx = *world.ctx;
    TRY(world.bodies.load(in));
    if (!world_reserve_slots(world, world.bodies.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < world.bodies.size(); ++i) {
        const uint32_t slot = world.bodies.index_at(i);
        BodyConfig& c = world.body_config[slot];
        uint32_t shape_count = 0;
        TRY(in.get(&c.user));
        TRY(in.get(&c.type));
        TRY(in.get(&c.flags));
        TRY(in.get(&c.collision_group));
        TRY(in.get(&shape_count));
        TRY(in.get(&c.mass_override));
        TRY(in.get(&c.inertia_override));
        TRY(in.get(&c.inertia_rotation_override));
        TRY(in.get(&c.com_override));
        TRY(in.get(&c.linear_damping));
        TRY(in.get(&c.angular_damping));
        TRY(in.get(&c.max_linear_speed));
        TRY(in.get(&c.max_angular_speed));
        TRY(in.get(&c.sleep_threshold_scale));
        if (c.type < AGES_PHYS_BODY_STATIC || c.type > AGES_PHYS_BODY_DYNAMIC ||
            shape_count > AGES_PHYS_MAX_SHAPES_PER_BODY || uint64_t(shape_count) * sizeof(ShapeDef) > in.remaining())
            return AGES_ERR_CORRUPT_DATA;
        if (shape_count) {
            c.shapes = ctx.host.alloc<Shape>(shape_count, AGES_MEM_STATE);
            if (!c.shapes) return AGES_ERR_OUT_OF_MEMORY;
            memset(static_cast<void*>(c.shapes), 0, size_t(shape_count) * sizeof(Shape));
            c.shape_count = shape_count;
            for (uint32_t s = 0; s < shape_count; ++s) TRY(load_shape(ctx, c.shapes[s], c.type, in));
        }
        TRY(in.get(&world.body_mass[slot]));
        TRY(in.get(&world.body_motion[slot]));
        TRY(in.get(&world.body_status[slot]));
        TRY(in.get(&world.body_bounds[slot]));
        if (!finite_reals(&world.body_mass[slot], offsetof(BodyMass, sleep_counter_threshold)) ||
            !finite_reals(&world.body_motion[slot], sizeof(BodyMotion)) ||
            !finite_reals(&world.body_bounds[slot], sizeof(AABB3)))
            return AGES_ERR_CORRUPT_DATA;
        world.body_spatial[slot] = SpatialHandle{};
        world.body_step[slot].island = kNoBody;
        body_sync_partition(world, slot);
    }
    return AGES_OK;
}

ages_result load_ignored(World& world, BlobReader& in)
{
    uint32_t count = 0, zero = 0;
    TRY(in.get(&count));
    TRY(in.get(&zero));
    TRY(in.read_array(&world.ignore_pairs, count));
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t pair = world.ignore_pairs[i];
        const uint32_t a = uint32_t(pair >> 32), b = uint32_t(pair);
        if (a >= b || !world.bodies.id_of_index(a) || !world.bodies.id_of_index(b) ||
            (i && pair <= world.ignore_pairs[i - 1]))
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

ages_result load_events(World& world, BlobReader& in, bool create_contacts)
{
    uint32_t count = 0, zero = 0;
    TRY(in.get(&count));
    TRY(in.get(&zero));
    if (count > world.config.event_capacity) return AGES_ERR_CORRUPT_DATA;
    TRY(in.read_array(&world.events, count));
    world.event_head = 0;
    return collision_load_touching(world, in, create_contacts);
}

struct Chunk {
    uint32_t tag;
    bool present;
    ages_state_chunk header;
};

bool seek(BlobReader& in, uint32_t tag, ages_state_chunk& out)
{
    in.rewind();
    while (in.next_chunk(&out))
        if (out.tag == tag) return true;
    return false;
}

// Every world of one chunk, in the order PWLD made them.
template <class F>
ages_result load_chunk(Context& ctx, BlobReader& in, uint32_t tag, F fn)
{
    ages_state_chunk chunk;
    if (!seek(in, tag, chunk)) return AGES_ERR_CORRUPT_DATA;
    if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
    for (uint32_t i = 0; i < ctx.world_pool.size(); ++i) {
        World& world = *world_at(ctx, i);
        uint64_t id = 0;
        TRY(in.get(&id));
        if (id != world.id) return AGES_ERR_CORRUPT_DATA;
        TRY(fn(world));
    }
    return AGES_OK;
}

ages_result load_worlds(Context& ctx, BlobReader& in)
{
    ages_state_chunk chunk;
    if (!seek(in, kWorldTag, chunk)) return AGES_ERR_CORRUPT_DATA;
    if (chunk.version != kChunkVersion) return AGES_ERR_VERSION;
    TRY(ctx.world_pool.load(in));
    if (ctx.world_pool.slot_count() > AGES_PHYS_MAX_WORLDS) return AGES_ERR_CORRUPT_DATA;
    if (!ctx.worlds.resize(ctx.world_pool.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < ctx.worlds.size(); ++i) ctx.worlds[i] = nullptr;
    for (uint32_t i = 0; i < ctx.world_pool.size(); ++i) {
        World* world = world_new(ctx);
        if (!world) return AGES_ERR_OUT_OF_MEMORY;
        ctx.worlds[ctx.world_pool.index_at(i)] = world;
        world->id = ctx.world_pool.id_at(i);
        uint64_t id = 0;
        uint32_t pad = 0;
        TRY(in.get(&id));
        TRY(in.get(&world->config));
        TRY(in.get(&world->step_count));
        TRY(in.get(&pad));
        const WorldConfig& c = world->config;
        if (id != world->id || !finite_reals(&c, offsetof(WorldConfig, flags)) || c.position_iterations < 1 ||
            c.position_iterations > int32_t(AGES_PHYS_MAX_ITERATIONS) || c.velocity_iterations < 0 ||
            c.velocity_iterations > int32_t(AGES_PHYS_MAX_ITERATIONS) || c.projection_iterations < 0 ||
            c.projection_iterations > int32_t(AGES_PHYS_MAX_ITERATIONS) || !c.event_capacity)
            return AGES_ERR_CORRUPT_DATA;
    }

    TRY(load_chunk(ctx, in, kBodyTag, [&](World& w) { return load_bodies(w, in); }));
    TRY(load_chunk(ctx, in, kJointTag, [&](World& w) { return joints_load(*w.joints, w, in); }));
    TRY(load_chunk(ctx, in, kIgnoreTag, [&](World& w) { return load_ignored(w, in); }));
    // PCOL may be skipped: contacts are then re-detected on the next step.
    const bool contacts = seek(in, kContactTag, chunk) && chunk.version == kChunkVersion;
    if (contacts) TRY(load_chunk(ctx, in, kContactTag, [&](World& w) { return collision_load(w, in); }));
    return load_chunk(ctx, in, kEventTag, [&](World& w) { return load_events(w, in, !contacts); });
}

}  // namespace

#ifdef AGES_PHYS_TEST_STATE_SCHEMA  // test-only image, see plugin.cpp
constexpr uint32_t kStateSchema = AGES_PHYS_TEST_STATE_SCHEMA;
#else
constexpr uint32_t kStateSchema = AGES_PHYS_STATE_SCHEMA;
#endif

ages_result state_save(Context& ctx, const ages_writer* out)
{
    BlobWriter w(ctx.host, "phys", kStateSchema);
    const uint32_t zero = 0;

    if (!(w.begin_chunk(kWorldTag, kChunkVersion, AGES_CHUNK_REQUIRED) && ctx.world_pool.save(w)))
        return w.finish(out);
    for (uint32_t i = 0; i < ctx.world_pool.size(); ++i) {
        const World& world = *world_at(ctx, i);
        w.put(world.id);
        w.put(world.config);
        w.put(world.step_count);
        w.put(zero);
    }
    w.end_chunk();

    // The writer's errors are sticky; finish() reports them.
    const uint32_t required = AGES_CHUNK_REQUIRED;
    save_chunk(ctx, w, kBodyTag, required, [&](const World& world) { return save_bodies(world, w); });
    save_chunk(ctx, w, kJointTag, required, [&](const World& world) { return joints_save(*world.joints, world, w); });
    save_chunk(ctx, w, kIgnoreTag, required, [&](const World& world) {
        const uint32_t count = world.ignore_pairs.size();
        return w.put(count) && w.put(zero) &&
               w.write(world.ignore_pairs.data(), uint64_t(count) * sizeof(uint64_t));
    });
    save_chunk(ctx, w, kContactTag, 0, [&](const World& world) { return collision_save(world, w); });
    save_chunk(ctx, w, kEventTag, required, [&](const World& world) { return save_events(world, w); });
    return w.finish(out);
}

ages_result state_load(Context& ctx, const void* blob, uint64_t size)
{
    BlobReader in;
    TRY(in.open(blob, size, "phys"));
    if (in.schema() != kStateSchema) return AGES_ERR_VERSION;
    ages_state_chunk chunk;
    while (in.next_chunk(&chunk)) {
        if ((chunk.flags & AGES_CHUNK_REQUIRED) && chunk.tag != kWorldTag && chunk.tag != kBodyTag &&
            chunk.tag != kJointTag && chunk.tag != kIgnoreTag && chunk.tag != kEventTag && chunk.tag != kContactTag)
            return AGES_ERR_VERSION;
    }

    context_clear_worlds(ctx);
    const ages_result r = load_worlds(ctx, in);
    if (r != AGES_OK) {
        context_clear_worlds(ctx);
        ctx.world_pool.clear();
    }
    return r;
}

}  // namespace phys
}  // namespace ages
