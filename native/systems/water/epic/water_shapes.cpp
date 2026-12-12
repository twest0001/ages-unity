// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Buoyancy/Source/Runtime/Private/BuoyancyAlgorithms.cpp, Engine/Plugins/Experimental/Buoyancy/Source/Runtime/Public/BuoyancyAlgorithms.h, Engine/Plugins/Experimental/Buoyancy/Source/Runtime/Private/BuoyancySubsystem.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "src/water_core.h"

#include "ages/core/dmath.hpp"

// The box and convex path of the Buoyancy plugin: clip the shape by the water
// plane, take the volume and centre of what is below it, and add drag and lift
// per submerged triangle. Upstream's bounds subdivision belongs to its
// bounds-only approximation, which is not used here, so max_subdivisions and
// min_subdivision_volume have no effect. Its particle-volume scaling is left out.

namespace ages {
namespace water {

namespace {

constexpr uint32_t kMaxVertices = AGES_WATER_MAX_HULL_VERTICES;
constexpr uint32_t kMaxEdges = AGES_WATER_MAX_HULL_EDGES;
constexpr uint32_t kMaxFacePoints = 2 * AGES_WATER_MAX_FACE_VERTICES;

const uint32_t kBoxFaceCounts[6] = {4, 4, 4, 4, 4, 4};
// Vertex index bits choose the sign on each box axis.
const uint32_t kBoxFaceIndices[24] = {0, 2, 6, 4, 1, 5, 7, 3, 0, 1, 5, 4, 2, 6, 7, 3, 0, 1, 3, 2, 4, 6, 7, 5};
const uint32_t kBoxEdges[24] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 2, 1, 3, 4, 6, 5, 7, 0, 4, 1, 5, 2, 6, 3, 7};

// BuoyancyAlgorithms::ComputeTriangleAreaAndVolume. The normal is turned away
// from `inside`, so the face winding does not matter.
struct Triangle {
    ages_vec3 center, normal;
    float area, volume;
};

Triangle triangle(const ages_vec3& v0, const ages_vec3& v1, const ages_vec3& v2, const ages_vec3& inside)
{
    Triangle t;
    t.center = dmath::scale(dmath::add(dmath::add(v0, v1), v2), 1.0f / 3.0f);
    const ages_vec3 a = dmath::sub(v0, inside), b = dmath::sub(v1, inside), c = dmath::sub(v2, inside);
    t.volume = __builtin_fabsf(dmath::dot(dmath::cross(a, b), c) / 6.0f);
    const ages_vec3 n = dmath::cross(dmath::sub(v1, v0), dmath::sub(v2, v0));
    const float length = dmath::length(n);
    t.area = 0.5f * length;
    t.normal = length > 0.0f ? dmath::scale(n, 1.0f / length) : n;
    if (dmath::dot(t.normal, dmath::sub(t.center, inside)) < 0.0f) t.normal = dmath::scale(t.normal, -1.0f);
    return t;
}

struct Water {
    ages_vec3 point, normal, velocity;
};

struct Totals {
    ages_vec3 drag_force, drag_torque;
    ages_vec3 weighted_center;
    float center_weight, volume;
};

// BuoyancyAlgorithms::ComputeFluidForceForTriangle.
void triangle_forces(const ShapeWater& props, const ages_water_floater_state& state, const Water& water,
                     const Triangle& t, Totals& totals)
{
    const ages_vec3 arm = dmath::sub(t.center, state.center_of_mass);
    const ages_vec3 on_plane =
        dmath::sub(water.velocity, dmath::scale(water.normal, dmath::dot(water.velocity, water.normal)));
    const ages_vec3 body = dmath::add(state.linear_velocity, dmath::cross(state.angular_velocity, arm));
    const ages_vec3 relative = dmath::sub(on_plane, body);
    const float speed = dmath::length(relative);
    const float facing = dmath::dot(relative, t.normal);
    if (speed < 1e-8f || facing < 0.0f) return;

    const float fluid_area = t.area * facing / speed;
    const float k = 0.5f * props.density * speed * fluid_area;
    ages_vec3 force = dmath::scale(relative, k * props.drag);
    const ages_vec3 side = dmath::cross(t.normal, relative);
    const float side_length = dmath::length(side);
    if (side_length > 1e-8f)
        force = dmath::add(force, dmath::scale(dmath::cross(relative, dmath::scale(side, 1.0f / side_length)),
                                               k * props.lift));
    totals.drag_force = dmath::add(totals.drag_force, force);
    totals.drag_torque = dmath::add(totals.drag_torque, dmath::cross(arm, force));
}

void add_volume(const Triangle& t, Totals& totals)
{
    totals.weighted_center = dmath::add(totals.weighted_center, dmath::scale(t.center, t.area));
    totals.center_weight += t.area;
    totals.volume += t.volume;
}

struct Mesh {
    const ages_vec3* vertices; // world space
    uint32_t vertex_count;
    const uint32_t* face_vertex_counts;
    const uint32_t* face_indices;
    uint32_t face_count;
    const uint32_t* edges;
    uint32_t edge_count;
};

float mesh_volume(const Mesh& m)
{
    ages_vec3 inside = dmath::v3(0.0f, 0.0f, 0.0f);
    for (uint32_t i = 0; i < m.vertex_count; ++i) inside = dmath::add(inside, m.vertices[i]);
    inside = dmath::scale(inside, 1.0f / float(m.vertex_count));
    float volume = 0.0f;
    for (uint32_t f = 0, at = 0; f < m.face_count; at += m.face_vertex_counts[f++]) {
        const uint32_t n = m.face_vertex_counts[f];
        for (uint32_t k = 1; k + 1 < n; ++k)
            volume += triangle(m.vertices[m.face_indices[at]], m.vertices[m.face_indices[at + k]],
                               m.vertices[m.face_indices[at + k + 1]], inside)
                          .volume;
    }
    return volume;
}

// BuoyancyAlgorithms::ComputeSubmergedVolumeAndForcesForShape. Returns the
// depth of the deepest vertex below the plane (<= 0: nothing is submerged).
float clip_shape(const Mesh& m, const ShapeWater& props, const ages_water_floater_state& state, const Water& water,
                 Totals& totals)
{
    bool under[kMaxVertices];
    ages_vec3 inside = dmath::v3(0.0f, 0.0f, 0.0f);
    uint32_t inside_count = 0;
    float deepest = 0.0f;
    for (uint32_t i = 0; i < m.vertex_count; ++i) {
        const float depth = -dmath::dot(dmath::sub(m.vertices[i], water.point), water.normal);
        under[i] = depth > -1e-8f;
        if (!under[i]) continue;
        inside = dmath::add(inside, m.vertices[i]);
        ++inside_count;
        if (depth > deepest) deepest = depth;
    }
    if (!inside_count) return 0.0f;

    // FindAllIntersectionPoints / EdgePlaneIntersection.
    const auto cut = [&](uint32_t a, uint32_t b) {
        const ages_vec3 along = dmath::sub(m.vertices[b], m.vertices[a]);
        const float denominator = dmath::dot(along, water.normal);
        float t = denominator != 0.0f ? dmath::dot(dmath::sub(water.point, m.vertices[a]), water.normal) / denominator
                                      : 0.0f;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        return dmath::add(m.vertices[a], dmath::scale(along, t));
    };
    ages_vec3 cuts[kMaxEdges];
    uint32_t cut_count = 0;
    ages_vec3 cut_center = dmath::v3(0.0f, 0.0f, 0.0f);
    for (uint32_t e = 0; e < m.edge_count && e < kMaxEdges; ++e) {
        const uint32_t a = m.edges[2 * e], b = m.edges[2 * e + 1];
        if (under[a] == under[b]) continue;
        cuts[cut_count] = cut(a, b);
        cut_center = dmath::add(cut_center, cuts[cut_count]);
        inside = dmath::add(inside, cuts[cut_count]);
        ++cut_count;
        ++inside_count;
    }
    inside = dmath::scale(inside, 1.0f / float(inside_count));

    // The submerged part of every face.
    for (uint32_t f = 0, at = 0; f < m.face_count; at += m.face_vertex_counts[f++]) {
        const uint32_t n = m.face_vertex_counts[f];
        ages_vec3 polygon[kMaxFacePoints];
        uint32_t count = 0;
        ages_vec3 center = dmath::v3(0.0f, 0.0f, 0.0f);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = m.face_indices[at + i], b = m.face_indices[at + (i + 1) % n];
            if (under[a] != under[b] && count < kMaxFacePoints) {
                polygon[count] = cut(a, b);
                center = dmath::add(center, polygon[count++]);
            }
            if (under[b] && count < kMaxFacePoints) {
                polygon[count] = m.vertices[b];
                center = dmath::add(center, polygon[count++]);
            }
        }
        if (!count) continue;
        center = dmath::scale(center, 1.0f / float(count));
        for (uint32_t i = 0; i < count; ++i) {
            const Triangle t = triangle(polygon[i], polygon[(i + 1) % count], center, inside);
            if (!(t.area > 0.0f)) continue;
            add_volume(t, totals);
            triangle_forces(props, state, water, t, totals);
        }
    }

    // The cap on the water plane: SortIntersectionPointsByAngle, then a fan.
    if (cut_count >= 3) {
        cut_center = dmath::scale(cut_center, 1.0f / float(cut_count));
        float angles[kMaxEdges];
        ages_vec3 sorted[kMaxEdges];
        const ages_vec3 start = dmath::normalize(dmath::sub(cuts[0], cut_center), dmath::v3(0.0f, 0.0f, 0.0f));
        for (uint32_t i = 0; i < cut_count; ++i) {
            const ages_vec3 d = dmath::normalize(dmath::sub(cuts[i], cut_center), start);
            float angle = i ? dmath::atan2(dmath::dot(dmath::cross(start, d), water.normal), dmath::dot(start, d)) : 0.0f;
            if (angle < 0.0f) angle += dmath::kTwoPi;
            uint32_t k = i;
            for (; k > 0 && angle < angles[k - 1]; --k) {
                angles[k] = angles[k - 1];
                sorted[k] = sorted[k - 1];
            }
            angles[k] = angle;
            sorted[k] = cuts[i];
        }
        for (uint32_t i = 0; i < cut_count; ++i) {
            const Triangle t = triangle(sorted[i], sorted[(i + 1) % cut_count], cut_center, inside);
            add_volume(t, totals);
        }
    }
    return deepest;
}

} // namespace

// The per-shape loop and the force section of the buoyancy subsystem.
void float_shapes(const Frame& frame, const FloaterView& floater, const ages_water_floater_state& state,
                  double time, float dt, const ShapeWater& props, const HullLookup& hulls, const Sampler& water,
                  ages_water_floater_result& out)
{
    const ages_water_buoyancy& p = *floater.params;
    const ages_quat rotation = dmath::quat_normalize(state.rotation);
    uint32_t query = 0;
    if (p.flags & AGES_WATER_FLOAT_WAVES) query |= AGES_WATER_QUERY_WAVES;
    if (p.flags & AGES_WATER_FLOAT_SIMPLE_WAVES) query |= AGES_WATER_QUERY_SIMPLE_WAVES;

    ages_vec3 buoyancy = dmath::v3(0.0f, 0.0f, 0.0f), buoyancy_torque = buoyancy;
    ages_vec3 drag = buoyancy, drag_torque = buoyancy, water_velocity = buoyancy;
    float submerged = 0.0f, total = 0.0f, deepest = 0.0f;

    for (uint32_t s = 0; s < floater.shape_count; ++s) {
        const ages_water_shape& shape = floater.shapes[s];
        ages_vec3 world[kMaxVertices];
        Mesh mesh = {world, 0, nullptr, nullptr, 0, nullptr, 0};
        HullView hull = {};
        if (shape.kind == AGES_WATER_SHAPE_BOX) {
            mesh = {world, 8, kBoxFaceCounts, kBoxFaceIndices, 6, kBoxEdges, 12};
        } else {
            if (!hulls.find(hulls.self, shape.hull_id, hull) || hull.vertex_count > kMaxVertices) continue;
            mesh = {world, hull.vertex_count, hull.face_vertex_counts, hull.face_indices,
                    hull.face_count, hull.edges, hull.edge_count};
        }

        const ages_quat local = dmath::quat_normalize(shape.local.rot);
        ages_vec3 center = dmath::v3(0.0f, 0.0f, 0.0f);
        for (uint32_t i = 0; i < mesh.vertex_count; ++i) {
            ages_vec3 v;
            if (shape.kind == AGES_WATER_SHAPE_BOX) {
                const ages_vec3& h = shape.half_extents;
                v = dmath::v3((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z); // AGES-AXIS-OK: box space
            } else {
                v = hull.vertices[i];
            }
            v = dmath::add(shape.local.pos, dmath::quat_rotate(local, dmath::mul(shape.local.scale, v)));
            world[i] = dmath::add(state.position, dmath::quat_rotate(rotation, v));
            center = dmath::add(center, world[i]);
        }
        center = dmath::scale(center, 1.0f / float(mesh.vertex_count));
        const float volume = mesh_volume(mesh);
        total += volume;

        // One water plane per shape, sampled under its centre.
        ages_water_sample sample;
        water.sample(water.self, center, time, query, sample, nullptr);
        if (!(sample.flags & AGES_WATER_SAMPLE_HAS_BODY) || (sample.flags & AGES_WATER_SAMPLE_EXCLUDED) ||
            !(sample.depth > 1e-8f))
            continue;
        const Water plane = {sample.surface_position, sample.normal, sample.velocity};

        Totals totals = {};
        const float depth = clip_shape(mesh, props, state, plane, totals);
        if (!(totals.center_weight > 0.0f)) continue;
        const ages_vec3 submerged_center = dmath::scale(totals.weighted_center, 1.0f / totals.center_weight);
        const float wet = totals.volume < volume ? totals.volume : volume;

        // Archimedes, straight up, at the submerged centre.
        const ages_vec3 force = dmath::scale(frame.up, props.density * wet * props.gravity);
        buoyancy = dmath::add(buoyancy, force);
        buoyancy_torque = dmath::add(
            buoyancy_torque, dmath::cross(dmath::sub(submerged_center, state.center_of_mass), force));
        drag = dmath::add(drag, totals.drag_force);
        drag_torque = dmath::add(drag_torque, totals.drag_torque);
        water_velocity = dmath::add(water_velocity, dmath::scale(sample.velocity, wet));

        submerged += wet;
        out.in_water_mask |= 1u << s;
        if (depth > deepest || out.body.id == AGES_NULL_ID) {
            deepest = depth;
            out.body = sample.body;
        }
    }

    // Semi-implicit drag: it may stop the motion relative to the water, never
    // reverse it.
    if (submerged > 0.0f) {
        const ages_vec3 relative =
            dmath::sub(dmath::scale(water_velocity, 1.0f / submerged), state.linear_velocity);
        const float speed = dmath::length(relative);
        if (speed > 1e-8f) {
            const float along = dmath::dot(dmath::scale(drag, dt / state.mass_kg), relative) / speed;
            if (along > 1e-8f) drag = dmath::scale(drag, 1.0f / (1.0f + along / speed));
        }
        const float spin = dmath::length(state.angular_velocity);
        if (spin > 1e-8f) {
            ages_vec3 t = dmath::quat_rotate(dmath::quat_conjugate(rotation), drag_torque);
            t.x = state.inertia.x > 0.0f ? t.x / state.inertia.x : 0.0f; // AGES-AXIS-OK: body space
            t.y = state.inertia.y > 0.0f ? t.y / state.inertia.y : 0.0f; // AGES-AXIS-OK: body space
            t.z = state.inertia.z > 0.0f ? t.z / state.inertia.z : 0.0f; // AGES-AXIS-OK: body space
            const ages_vec3 change = dmath::scale(dmath::quat_rotate(rotation, t), dt);
            const float along = -dmath::dot(change, state.angular_velocity) / spin;
            if (along > 1e-8f) drag_torque = dmath::scale(drag_torque, 1.0f / (1.0f + along / spin));
        }
    }

    out.force = dmath::add(buoyancy, drag);
    out.torque = dmath::add(buoyancy_torque, drag_torque);
    out.immersion = deepest;
    out.submerged_fraction = total > 0.0f ? (submerged < total ? submerged / total : 1.0f) : 0.0f;
    if (out.in_water_mask) out.flags |= AGES_WATER_RESULT_IN_WATER;
}

} // namespace water
} // namespace ages
