// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Bodies and shapes: validation and conversion from ABI descs, mass properties,
// bounds and the broadphase entry, creation and destruction.
#include <math.h>
#include <string.h>

#include "joints_api.hpp"
#include "solver_api.hpp"
#include "validate.hpp"
#include "world.hpp"

namespace ages {
namespace phys {
namespace {

constexpr uint32_t kShapeFlagMask = 0xFF;
constexpr uint32_t kBodyFlagMask = 0xFFF;
constexpr uint32_t kMaxFaceMaterials = 65536;

Real abs_r(Real v) { return v < 0 ? -v : v; }
Real max_abs3(const Vec3& v)
{
    Real m = abs_r(v.x);
    if (abs_r(v.y) > m) m = abs_r(v.y);
    if (abs_r(v.z) > m) m = abs_r(v.z);
    return m;
}

bool kind_needs_non_dynamic(int32_t kind) { return kind == AGES_PHYS_GEOM_MESH || kind == AGES_PHYS_GEOM_HEIGHTFIELD; }

GeomType asset_type(int32_t kind)
{
    return kind == AGES_PHYS_GEOM_CONVEX ? GeomType::Convex
           : kind == AGES_PHYS_GEOM_MESH ? GeomType::TriangleMesh
                                         : GeomType::HeightField;
}

ages_result shape_from_desc(Context& ctx, const ages_phys_shape_desc& d, int32_t body_type, ShapeDef& out)
{
    const Units& units = ctx.units;
    out = ShapeDef{};
    if (d.geom < AGES_PHYS_GEOM_SPHERE || d.geom > AGES_PHYS_GEOM_HEIGHTFIELD) return AGES_ERR_INVALID_ARG;
    if (d.flags & ~kShapeFlagMask) return AGES_ERR_INVALID_ARG;
    if (!finite_v(d.local.pos) || !unit_q(d.local.rot) || !finite_v(d.local.scale)) return AGES_ERR_INVALID_ARG;
    if (d.local.scale.x == 0 || d.local.scale.y == 0 || d.local.scale.z == 0) return AGES_ERR_INVALID_ARG;
    if (!finite_v(d.p0) || !finite_v(d.p1) || !finite_f(d.radius) || !finite_f(d.margin) ||
        !finite_f(d.walkable_slope_cos))
        return AGES_ERR_INVALID_ARG;
    if (d.filter.channel >= AGES_PHYS_MAX_CHANNELS) return AGES_ERR_INVALID_ARG;
    if (d.face_material_count > kMaxFaceMaterials || (d.face_material_count && !d.face_materials))
        return AGES_ERR_INVALID_ARG;

    out.kind = d.geom;
    out.flags = d.flags;
    out.local_pos = units.vec_in(d.local.pos);
    out.local_rot = Units::rot_in(d.local.rot);
    out.scale = Units::dir_in(d.local.scale);
    out.walkable_slope_cos = d.walkable_slope_cos;
    out.material_id = d.material_id;
    out.user = d.user;
    out.filter = d.filter;

    switch (d.geom) {
    case AGES_PHYS_GEOM_SPHERE:
        if (!(d.radius > 0)) return AGES_ERR_INVALID_ARG;
        out.radius = units.length_in(d.radius);
        break;
    case AGES_PHYS_GEOM_BOX:
        if (!(d.p0.x > 0 && d.p0.y > 0 && d.p0.z > 0) || d.margin < 0) return AGES_ERR_INVALID_ARG;
        out.p0 = units.vec_in(d.p0);
        out.margin = units.length_in(d.margin);
        break;
    case AGES_PHYS_GEOM_CAPSULE:
        if (!(d.radius > 0)) return AGES_ERR_INVALID_ARG;
        out.radius = units.length_in(d.radius);
        out.p0 = units.vec_in(d.p0);
        out.p1 = units.vec_in(d.p1);
        break;
    default:
        out.geometry_id = d.geometry_id;
        out.margin = d.margin < 0 ? Real(-1) : units.length_in(d.margin);
        if (kind_needs_non_dynamic(d.geom) && body_type == AGES_PHYS_BODY_DYNAMIC) return AGES_ERR_INVALID_ARG;
        out.face_material_count = d.geom == AGES_PHYS_GEOM_CONVEX ? 0 : d.face_material_count;
        break;
    }
    return AGES_OK;
}

void shape_release(Context& ctx, Shape& shape)
{
    if (shape.asset && shape.asset->use_count) --shape.asset->use_count;
    shape.asset = nullptr;
    ctx.host.free(shape.face_materials);
    shape.face_materials = nullptr;
}

void body_mass_default(BodyMass& m)
{
    m.mass = 1;
    m.inertia = Vec3(40, 40, 40);   // 1 kg sphere of radius 10 cm
    m.com = Vec3();
    m.rom = Rotation3();
}

}  // namespace

ages_result shape_derive(Context& ctx, Shape& shape)
{
    const ShapeDef& def = shape.def;
    shape.local = RigidTransform3();
    shape.local.rotation = def.local_rot;
    shape.local.translation = def.local_pos;
    shape.geom = GeomRef{};
    shape.asset = nullptr;
    GeomRef& g = shape.geom;
    const Vec3 abs_scale(abs_r(def.scale.x), abs_r(def.scale.y), abs_r(def.scale.z));
    const Real uniform = max_abs3(def.scale);

    switch (def.kind) {
    case AGES_PHYS_GEOM_SPHERE:
        g.type = GeomType::Sphere;
        g.radius = def.radius * uniform;
        break;
    case AGES_PHYS_GEOM_BOX: {
        g.type = GeomType::Box;
        const Vec3 half = def.p0 * abs_scale;
        Real margin = def.margin;
        if (margin > half.x) margin = half.x;
        if (margin > half.y) margin = half.y;
        if (margin > half.z) margin = half.z;
        g.margin = margin;
        g.p1 = half - Vec3(margin, margin, margin);
        g.p0 = -g.p1;
        break;
    }
    case AGES_PHYS_GEOM_CAPSULE:
        g.type = GeomType::Capsule;
        g.radius = def.radius * uniform;
        g.p0 = def.p0 * uniform;
        g.p1 = def.p1 * uniform;
        break;
    default: {
        GeometryRecord* record = geometry_find(ctx, def.geometry_id);
        if (!record) return AGES_ERR_NOT_FOUND;
        if (record->asset.type != asset_type(def.kind)) return AGES_ERR_INVALID_ARG;
        g.type = record->asset.type;
        g.data = record->asset.data;
        g.margin = def.margin < 0 ? record->asset.margin : def.margin;
        g.scale = def.scale;
        g.flags = record->asset.geom_flags;
        if (def.scale.x != 1 || def.scale.y != 1 || def.scale.z != 1) g.flags |= kGeomFlagScaled;
        shape.asset = record;
        ++record->use_count;
        break;
    }
    }
    return AGES_OK;
}

void shapes_free(Context& ctx, Shape* shapes, uint32_t count)
{
    if (!shapes) return;
    for (uint32_t i = 0; i < count; ++i) shape_release(ctx, shapes[i]);
    ctx.host.free(shapes);
}

ages_result shapes_build(Context& ctx, const ages_phys_shape_desc* descs, uint32_t count, int32_t body_type,
                         Shape** out_shapes)
{
    *out_shapes = nullptr;
    if (count > AGES_PHYS_MAX_SHAPES_PER_BODY || (count && !descs)) return AGES_ERR_INVALID_ARG;
    if (!count) return AGES_OK;
    Shape* shapes = ctx.host.alloc<Shape>(count, AGES_MEM_STATE);
    if (!shapes) return AGES_ERR_OUT_OF_MEMORY;
    memset(static_cast<void*>(shapes), 0, size_t(count) * sizeof(Shape));

    ages_result r = AGES_OK;
    uint32_t built = 0;
    for (; built < count && r == AGES_OK; ++built) {
        Shape& s = shapes[built];
        r = shape_from_desc(ctx, descs[built], body_type, s.def);
        if (r != AGES_OK) break;
        if (s.def.face_material_count) {
            s.face_materials = ctx.host.alloc<uint64_t>(s.def.face_material_count, AGES_MEM_STATE);
            if (!s.face_materials) {
                r = AGES_ERR_OUT_OF_MEMORY;
                break;
            }
            memcpy(s.face_materials, descs[built].face_materials, size_t(s.def.face_material_count) * sizeof(uint64_t));
        }
        r = shape_derive(ctx, s);
        if (r != AGES_OK) break;
    }
    if (r != AGES_OK) {
        shapes_free(ctx, shapes, count);
        return r;
    }
    *out_shapes = shapes;
    return AGES_OK;
}

void body_update_mass(World& world, uint32_t slot)
{
    Context& ctx = *world.ctx;
    const BodyConfig& body = world.body_config[slot];
    BodyMass& m = world.body_mass[slot];
    m = BodyMass{};

    AABB3 bounds = AABB3{Vec3(), Vec3()};
    uint32_t shape_flags = 0;
    for (uint32_t i = 0; i < body.shape_count; ++i) {
        const Shape& s = body.shapes[i];
        const AABB3 b = geom_world_bounds(s.geom, s.local);
        if (i == 0)
            bounds = b;
        else
            bounds.grow_to_include(b);
        shape_flags |= s.def.flags;
    }
    m.local_bounds = bounds;
    m.shape_flags = shape_flags;

    const Material& first = body.shape_count ? ctx.material_of(body.shapes[0], -1) : ctx.materials[0];
    const Real scale = body.sleep_threshold_scale > 0 ? body.sleep_threshold_scale : Real(1);
    const Real lin = first.sleep_linear * scale;
    const Real ang = first.sleep_angular * scale;
    m.sleep_linear_sq = lin * lin;
    m.sleep_angular_sq = ang * ang;
    m.sleep_counter_threshold = first.sleep_counter;
    m.linear_drag = body.linear_damping + first.linear_drag;
    m.angular_drag = body.angular_damping + first.angular_drag;

    if (body.type != AGES_PHYS_BODY_DYNAMIC) return;

    Array<MassProperties> props(ctx.host, AGES_MEM_TEMP);
    Array<RigidTransform3> locals(ctx.host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < body.shape_count; ++i) {
        const Shape& s = body.shapes[i];
        if (s.def.flags & AGES_PHYS_SHAPE_NO_MASS) continue;
        MassProperties p = {};
        if (!geom_mass_properties(s.geom, ctx.material_of(s, -1).density, p)) continue;
        if (!props.push(p) || !locals.push(s.local)) break;
    }
    MassProperties total = {};
    if (!props.empty() && shapes_combine_mass(props.data(), locals.data(), props.size(), total) && total.mass > 0) {
        m.mass = total.mass;
        m.inertia = total.inertia_tensor_diagonal;
        m.com = total.center_of_mass;
        m.rom = total.rotation_of_mass;
    } else {
        body_mass_default(m);
    }
    if ((body.flags & AGES_PHYS_BODY_EXPLICIT_MASS) && body.mass_override > 0) {
        m.inertia *= body.mass_override / m.mass;
        m.mass = body.mass_override;
    }
    if (body.flags & AGES_PHYS_BODY_EXPLICIT_INERTIA) {
        m.inertia = body.inertia_override;
        m.rom = body.inertia_rotation_override;
    }
    if (body.flags & AGES_PHYS_BODY_EXPLICIT_COM) m.com = body.com_override;

    const Real floor = m.mass * Real(1.e-4);   // keep the principal values invertible
    if (!(m.inertia.x > floor)) m.inertia.x = floor;
    if (!(m.inertia.y > floor)) m.inertia.y = floor;
    if (!(m.inertia.z > floor)) m.inertia.z = floor;
    m.inv_m = Real(1) / m.mass;
    m.inv_i = Vec3(Real(1) / m.inertia.x, Real(1) / m.inertia.y, Real(1) / m.inertia.z);
}

void body_update_bounds(World& world, uint32_t slot, Real dt)
{
    const BodyConfig& body = world.body_config[slot];
    const RigidTransform3 actor = world.actor_transform(slot);
    AABB3 bounds = AABB3{actor.translation, actor.translation};
    for (uint32_t i = 0; i < body.shape_count; ++i) {
        const Shape& s = body.shapes[i];
        const AABB3 b = geom_world_bounds(s.geom, s.local * actor);
        if (i == 0)
            bounds = b;
        else
            bounds.grow_to_include(b);
    }
    // Half the cull distance on each side: two entries overlap exactly when their
    // gap is within the cull distance.
    bounds.thicken(world.config.cull_distance * Real(0.5));
    if (dt > 0 && (body.flags & AGES_PHYS_BODY_MACD)) {
        const Vec3 move = world.body_motion[slot].v * dt;
        AABB3 swept = bounds;
        swept.min += move;
        swept.max += move;
        bounds.grow_to_include(swept);
    }
    world.body_bounds[slot] = bounds;
}

void body_sync_partition(World& world, uint32_t slot)
{
    SpatialHandle& handle = world.body_spatial[slot];
    const uint32_t flags = world.body_mass[slot].shape_flags;
    const bool present = !world.is_disabled(slot) &&
                         (flags & (AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_QUERY | AGES_PHYS_SHAPE_PROBE)) != 0;
    if (!present) {
        if (handle.index != SpatialHandle{}.index) world.partition.remove(handle);
        handle = SpatialHandle{};
        return;
    }
    SpatialCategory category = SpatialCategory::Dynamic;
    if (!(flags & (AGES_PHYS_SHAPE_SIM | AGES_PHYS_SHAPE_PROBE)))
        category = SpatialCategory::QueryOnly;
    else if (world.body_config[slot].type == AGES_PHYS_BODY_STATIC)
        category = SpatialCategory::Static;
    if (handle.index == SpatialHandle{}.index)
        world.partition.insert(slot, world.body_bounds[slot], category, handle);
    else
        world.partition.update(slot, world.body_bounds[slot], category, handle);
}

bool world_reserve_slots(World& world, uint32_t slots)
{
    if (slots <= world.body_config.size()) return true;
    return world.body_config.resize(slots) && world.body_mass.resize(slots) && world.body_motion.resize(slots) &&
           world.body_status.resize(slots) && world.body_step.resize(slots) && world.body_spatial.resize(slots) &&
           world.body_bounds.resize(slots);
}

namespace {

ages_result body_desc_validate(const ages_phys_body_desc& d)
{
    if (d.size < sizeof(ages_phys_body_desc)) return AGES_ERR_INVALID_ARG;
    if (d.version != AGES_PHYS_BODY_DESC_VERSION) return AGES_ERR_VERSION;
    if (d.type < AGES_PHYS_BODY_STATIC || d.type > AGES_PHYS_BODY_DYNAMIC) return AGES_ERR_INVALID_ARG;
    if (d.flags & ~kBodyFlagMask) return AGES_ERR_INVALID_ARG;
    const ages_vec3& sc = d.transform.scale;
    if (!finite_v(d.transform.pos) || !unit_q(d.transform.rot)) return AGES_ERR_INVALID_ARG;
    if (!(fabsf(sc.x - 1) <= 1e-4f && fabsf(sc.y - 1) <= 1e-4f && fabsf(sc.z - 1) <= 1e-4f))
        return AGES_ERR_INVALID_ARG;
    if (!finite_v(d.linear_velocity) || !finite_v(d.angular_velocity)) return AGES_ERR_INVALID_ARG;
    const float nonneg[] = {d.mass, d.linear_damping, d.angular_damping, d.max_linear_speed, d.max_angular_speed,
                            d.sleep_threshold_scale};
    for (float v : nonneg)
        if (!finite_f(v) || v < 0) return AGES_ERR_INVALID_ARG;
    if ((d.flags & AGES_PHYS_BODY_EXPLICIT_MASS) && !(d.mass > 0)) return AGES_ERR_INVALID_ARG;
    if (d.flags & AGES_PHYS_BODY_EXPLICIT_INERTIA) {
        if (!finite_v(d.inertia) || !(d.inertia.x > 0 && d.inertia.y > 0 && d.inertia.z > 0) ||
            !unit_q(d.inertia_rotation))
            return AGES_ERR_INVALID_ARG;
    }
    if ((d.flags & AGES_PHYS_BODY_EXPLICIT_COM) && !finite_v(d.center_of_mass)) return AGES_ERR_INVALID_ARG;
    return AGES_OK;
}

void body_fill(World& world, uint32_t slot, const ages_phys_body_desc& d, Shape* shapes)
{
    const Units& units = world.ctx->units;
    BodyConfig& c = world.body_config[slot];
    c = BodyConfig{};
    c.user = d.user;
    c.shapes = shapes;
    c.shape_count = d.shape_count;
    c.type = d.type;
    c.flags = d.flags;
    c.collision_group = d.collision_group;
    if (d.flags & AGES_PHYS_BODY_EXPLICIT_MASS) c.mass_override = d.mass;
    if (d.flags & AGES_PHYS_BODY_EXPLICIT_INERTIA) {
        c.inertia_override = units.vec_k2_in(d.inertia);
        c.inertia_rotation_override = Units::rot_in(d.inertia_rotation);
    }
    if (d.flags & AGES_PHYS_BODY_EXPLICIT_COM) c.com_override = units.vec_in(d.center_of_mass);
    c.linear_damping = d.linear_damping;
    c.angular_damping = d.angular_damping;
    c.max_linear_speed = units.length_in(d.max_linear_speed);
    c.max_angular_speed = d.max_angular_speed;
    c.sleep_threshold_scale = d.sleep_threshold_scale;

    BodyStatus& status = world.body_status[slot];
    status = BodyStatus{};
    if (d.flags & AGES_PHYS_BODY_DISABLED) status.bits |= kBodyDisabled;
    if ((d.flags & AGES_PHYS_BODY_START_ASLEEP) && d.type == AGES_PHYS_BODY_DYNAMIC)
        status.bits |= kBodyAsleep | kBodyReportedAsleep;

    BodyMotion& motion = world.body_motion[slot];
    motion = BodyMotion{};
    motion.x = motion.p = motion.target_x = units.vec_in(d.transform.pos);
    motion.r = motion.q = motion.target_r = Units::rot_in(d.transform.rot);
    if (d.type != AGES_PHYS_BODY_STATIC && !(status.bits & kBodyAsleep)) {
        motion.v = units.vec_in(d.linear_velocity);
        motion.w = Units::dir_in(d.angular_velocity);
        motion.v_smooth = motion.v;
        motion.w_smooth = motion.w;
        if (d.type == AGES_PHYS_BODY_KINEMATIC && world.is_moving_kinematic(slot))
            status.kinematic_mode = kTargetVelocity;
    }

    world.body_step[slot] = BodyStep{kNoBody, 0};
    world.body_spatial[slot] = SpatialHandle{};
    body_update_mass(world, slot);
    body_update_bounds(world, slot, 0);
    body_sync_partition(world, slot);
}

}  // namespace

ages_result bodies_create(World& world, const ages_phys_body_desc* descs, uint32_t count, ages_phys_body* out)
{
    if (!descs || !out) return count ? AGES_ERR_INVALID_ARG : AGES_OK;
    if (count > AGES_PHYS_MAX_BODIES - world.bodies.size()) return AGES_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < count; ++i) {
        const ages_result r = body_desc_validate(descs[i]);
        if (r != AGES_OK) return r;
    }

    Context& ctx = *world.ctx;
    Array<Shape*> shapes(ctx.host, AGES_MEM_TEMP);
    if (!shapes.resize(count)) return AGES_ERR_OUT_OF_MEMORY;
    ages_result r = AGES_OK;
    for (uint32_t i = 0; i < count && r == AGES_OK; ++i)
        r = shapes_build(ctx, descs[i].shapes, descs[i].shape_count, descs[i].type, &shapes[i]);

    uint32_t made = 0;
    while (r == AGES_OK && made < count) {
        const uint64_t id = world.bodies.alloc();
        if (!id) {
            r = AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        if (!world_reserve_slots(world, world.bodies.slot_count())) {
            world.bodies.free(id);
            r = AGES_ERR_OUT_OF_MEMORY;
            break;
        }
        body_fill(world, HandlePool::index(id), descs[made], shapes[made]);
        shapes[made] = nullptr;
        out[made].id = id;
        ++made;
    }

    if (r != AGES_OK) {
        while (made) body_destroy(world, HandlePool::index(out[--made].id));
        for (uint32_t i = 0; i < count; ++i) shapes_free(ctx, shapes[i], descs[i].shape_count);
        memset(out, 0, size_t(count) * sizeof(*out));
    }
    return r;
}

void body_destroy(World& world, uint32_t slot)
{
    collision_wake_neighbours(world, slot);
    collision_remove_body(world, slot);
    joints_on_body_destroyed(*world.joints, world, slot);

    uint32_t kept = 0;
    for (uint32_t i = 0; i < world.ignore_pairs.size(); ++i) {
        const uint64_t pair = world.ignore_pairs[i];
        if (uint32_t(pair >> 32) != slot && uint32_t(pair) != slot) world.ignore_pairs[kept++] = pair;
    }
    world.ignore_pairs.resize(kept);

    SpatialHandle& handle = world.body_spatial[slot];
    if (handle.index != SpatialHandle{}.index) world.partition.remove(handle);
    handle = SpatialHandle{};

    BodyConfig& config = world.body_config[slot];
    shapes_free(*world.ctx, config.shapes, config.shape_count);
    config = BodyConfig{};
    world.body_mass[slot] = BodyMass{};
    world.body_motion[slot] = BodyMotion{};
    world.body_status[slot] = BodyStatus{};
    world.body_step[slot] = BodyStep{kNoBody, 0};
    world.body_bounds[slot] = AABB3{};
    world.bodies.free(world.bodies.id_of_index(slot));
}

}  // namespace phys
}  // namespace ages
